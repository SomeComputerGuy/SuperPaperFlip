package io.github.somecomputerguy.superpaperflip;

import android.app.Presentation;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Shader;
import android.hardware.display.DisplayManager;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.Display;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.TextView;

/** The other screen of a handheld with two: the app's own picture, and once a game is open its cast, its logo and its Pure Hearts (PageScene), or the page of a level. */
final class SecondScreen implements DisplayManager.DisplayListener {
    private static final float WIDE = 1.45f;
    private static final int TRIES = 4, WAIT_MS = 500;
    private static final float LONGEST = 0.1f;  // seconds between two pictures

    private final MainActivity activity;
    private final DisplayManager displays;
    private Picture picture;
    private ViewGroup place;  // for the page in the app's own window, where there is no other screen
    private FrameLayout inside;  // the page there
    private boolean wanted;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final Runnable again = this::update;
    private int first = -1;  // the display of the app itself; -1: look again whether it is a TV
    private boolean onTv;
    private int failed = -1, tries;  // the display that did not take the picture, and how often

    SecondScreen(MainActivity activity) {
        this.activity = activity;
        displays = activity.getSystemService(DisplayManager.class);
    }

    void show() {
        if (wanted) return;
        wanted = true;
        failed = -1;
        displays.registerDisplayListener(this, handler);
        update();
    }

    /** null: only another screen shows the page */
    void place(ViewGroup to) {
        if (to == place) return;
        place = to;
        update();
    }

    void hide() {
        if (!wanted) return;
        wanted = false;
        displays.unregisterDisplayListener(this);
        update();
    }

    private void update() {
        renew();
        activity.placePerf();
    }

    private void renew() {
        handler.removeCallbacks(again);
        first = -1;
        Display d = second();
        ViewGroup to = d == null ? place : null;
        if (page(d != null || to != null, 0) == Native.PAGE_NONE) {
            d = null;
            to = null;
        }
        if (inside != null && inside.getParent() != to) {
            ((ViewGroup) inside.getParent()).removeView(inside);
            inside = null;
        }
        if (inside == null && to != null) to.addView(inside = page(activity, true));
        if (picture != null && (d == null || picture.getDisplay().getDisplayId() != d.getDisplayId())) {
            Picture old = picture;
            picture = null;
            old.dismiss();
        }
        if (picture != null || d == null || d.getDisplayId() == failed && tries >= TRIES) return;
        Picture p = new Picture(activity, d);
        p.setOnDismissListener(x -> {
            if (picture != p) return;
            picture = null;  // Android does that when the display changes
            activity.placePerf();
            handler.postDelayed(again, WAIT_MS);
        });
        try {
            p.show();
            picture = p;
        } catch (WindowManager.InvalidDisplayException | WindowManager.BadTokenException | SecurityException e) {
            Log.w("superpaperflip", "second screen", e);
            tries = d.getDisplayId() == failed ? tries + 1 : 1;
            failed = d.getDisplayId();
            // while the app comes to the front Android may refuse it
            if (tries < TRIES) handler.postDelayed(again, tries * WAIT_MS);
        }
    }

    private final float[] look = new float[Native.SECOND_LOOK];

    private int page(boolean there, float seconds) {
        int at = activity.getDisplay().getDisplayId();
        if (at != first) onTv = Displays.tv(activity.getDisplay());
        first = at;
        return Native.secondPage(there, activity.allOnTv(), onTv, wanted, activity.gameHeld(), seconds, look);
    }

    boolean there() { return second() != null; }

    /** where the page is now, or null */
    FrameLayout frame() { return picture != null ? picture.all : inside; }

    /** Not a TV: that shows what the first screen does. */
    private Display second() { return Displays.other(activity, activity.getDisplay().getDisplayId(), false); }

    @Override
    public void onDisplayAdded(int id) { onDisplayChanged(id); }

    @Override
    public void onDisplayRemoved(int id) { onDisplayChanged(id); }

    @Override
    public void onDisplayChanged(int id) {
        if (id == failed) failed = -1;
        update();
    }

    private FrameLayout page(Context c, boolean wide) {
        FrameLayout all = new FrameLayout(c);
        ImageView still = new ImageView(c);
        still.setImageResource(wide ? R.drawable.second_screen_wide : R.drawable.second_screen);
        still.setScaleType(ImageView.ScaleType.CENTER_CROP);
        all.addView(still);
        LevelPage level = new LevelPage(c, activity);
        View dark = new View(c);
        dark.setBackgroundColor(Color.BLACK);
        TextView close = GameUi.artButton(c, c.getString(R.string.page_close), v -> activity.switchOptions(), true);
        close.setVisibility(View.INVISIBLE);
        all.addView(new Alive(c, still, level, close, dark));
        all.addView(level);
        FrameLayout.LayoutParams below = new FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL);
        below.bottomMargin = Math.round(24 * c.getResources().getDisplayMetrics().density);
        all.addView(close, below);
        all.addView(dark);
        return all;
    }

    private final class Picture extends Presentation {
        private FrameLayout all;

        Picture(Context outer, Display d) { super(outer, d); }

        @Override
        protected void onCreate(Bundle state) {
            super.onCreate(state);
            setCancelable(false);
            getWindow().addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE);
            getWindow().setBackgroundDrawableResource(android.R.color.black);
            android.graphics.Rect size = getWindow().getWindowManager().getMaximumWindowMetrics().getBounds();
            setContentView(all = page(getContext(), size.width() > WIDE * size.height()));
            WindowInsetsController c = getWindow().getInsetsController();
            if (c == null) return;
            c.hide(WindowInsets.Type.systemBars());
            c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
        }
    }

    private final class Alive extends PageMotion.Pacer {
        private final View still, close, dark;
        private final LevelPage level;
        private boolean there;
        private final Paint gloom = new Paint(), files = new Paint();
        private Paint ground;  // what the scene is drawn over; null: it has its own
        private float last = PageMotion.seconds();

        Alive(Context c, View still, LevelPage level, View close, View dark) {
            super(c);
            this.still = still;
            this.level = level;
            this.close = close;
            this.dark = dark;
        }

        @Override
        void move() {
            float now = PageMotion.seconds();
            float seconds = Math.min(now - last, LONGEST);
            int page = page(true, seconds);
            last = now;
            if (page == Native.PAGE_NONE) {
                handler.post(again);
                return;
            }
            dark.setAlpha(1 - (1 - look[Native.BLACK]) * (1 - look[Native.DIM] / 2));
            level.setVisibility(page == Native.PAGE_LEVEL ? VISIBLE : INVISIBLE);
            close.setVisibility(page == Native.PAGE_TITLE && activity.optionsOnTop() ? VISIBLE : INVISIBLE);
            if (page == Native.PAGE_LEVEL) level.show(seconds);
            if (page != Native.PAGE_TITLE && page != Native.PAGE_DARK && page != Native.PAGE_FILES) return;
            final Paint below = page == Native.PAGE_DARK ? gloom : page == Native.PAGE_FILES ? files : null;
            if (below != ground) {
                ground = below;
                invalidate();
            }
            if (ground != null || !there) still.setVisibility(ground != null ? INVISIBLE : VISIBLE);
            if (!there && Native.secondScene()) {
                there = true;
                setAlpha(0);
                animate().alpha(1).setDuration(PageMotion.FADE_MS).withEndAction(() -> still.setVisibility(INVISIBLE));
            }
            if (there) invalidate();
        }

        @Override
        protected void onSizeChanged(int w, int h, int ow, int oh) {
            files.setShader(new LinearGradient(0, 0, 0, Math.max(1, h), 0xFFFF9900, 0xFFEBFF5C, Shader.TileMode.CLAMP));  // those of the game
        }

        @Override
        protected void onDraw(Canvas canvas) {
            if (ground != null) canvas.drawRect(0, 0, getWidth(), getHeight(), ground);
            if (!Native.secondScene()) return;
            Native.placeSecondScene(getWidth(), getHeight());
            PageScene.draw(PageScene.SECOND, canvas, PageMotion.seconds());
        }

        @Override
        protected void onDetachedFromWindow() {
            super.onDetachedFromWindow();
            PageScene.close(PageScene.SECOND);
        }
    }
}
