package io.github.somecomputerguy.superpaperflip;

import android.app.Presentation;
import android.content.Context;
import android.hardware.display.DisplayManager;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.Display;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.FrameLayout;

/** The game's picture on a TV that is connected to a phone or a handheld, in a window of its own. */
final class TvOutput implements DisplayManager.DisplayListener {
    private final MainActivity activity;
    private final DisplayManager displays;
    private static final int TRIES = 4, WAIT_MS = 500;

    private final Handler handler = new Handler(Looper.getMainLooper());
    private final Runnable again;
    private Window window;
    private int failed = -1, tries;  // the display that did not take the window, and how often

    TvOutput(MainActivity a) {
        activity = a;
        displays = a.getSystemService(DisplayManager.class);
        again = a::tvChanged;
        displays.registerDisplayListener(this, handler);
    }

    /** null: none, or the app itself is on it */
    Display display() {
        final Display here = activity.getDisplay();
        return here == null || here.getDisplayId() != Display.DEFAULT_DISPLAY ? null : Displays.other(activity, here.getDisplayId(), true);
    }

    /** The picture is there; else null. */
    Surface surface() { return window == null ? null : window.surface; }

    FrameLayout frame() { return window == null ? null : window.all; }

    /** on `tv`, or nowhere (null) */
    void show(Display tv) {
        if (window != null && (tv == null || window.getDisplay().getDisplayId() != tv.getDisplayId())) close();
        handler.removeCallbacks(again);
        if (window != null || tv == null || tv.getDisplayId() == failed && tries >= TRIES) return;
        final Window w = new Window(activity, tv);
        window = w;
        w.setOnDismissListener(x -> {
            if (window != w) return;
            close();  // Android does that when the display changes
            handler.postDelayed(again, WAIT_MS);
        });
        try {
            w.show();
            failed = -1;
        } catch (WindowManager.InvalidDisplayException | WindowManager.BadTokenException | SecurityException e) {
            Log.w("superpaperflip", "no window on the TV", e);
            window = null;
            tries = tv.getDisplayId() == failed ? tries + 1 : 1;
            failed = tv.getDisplayId();
            // while the app comes to the front Android may refuse it
            if (tries < TRIES) handler.postDelayed(again, tries * WAIT_MS);
        }
    }

    void tryAgain() { failed = -1; }

    void sizeSurface() { if (window != null) window.size(); }

    void applyDisplayMode() { if (window != null) Lossless.ask(window.getWindow(), activity.lossless.mode(window.getDisplay())); }

    private void close() {
        final Window w = window;
        window = null;
        activity.tvShown();  // the game draws elsewhere before this surface goes
        w.dismiss();
    }

    void release() {
        displays.unregisterDisplayListener(this);
        handler.removeCallbacks(again);
        if (window != null) close();
    }

    @Override
    public void onDisplayAdded(int id) { onDisplayChanged(id); }

    @Override
    public void onDisplayRemoved(int id) { onDisplayChanged(id); }

    @Override
    public void onDisplayChanged(int id) {
        if (id == failed) failed = -1;
        activity.tvChanged();
    }

    private final class Window extends Presentation implements SurfaceHolder.Callback {
        private Surface surface;
        private SurfaceHolder holder;
        private FrameLayout all;

        Window(Context outer, Display d) { super(outer, d); }

        @Override
        protected void onCreate(Bundle state) {
            super.onCreate(state);
            setCancelable(false);
            getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON | WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE);
            getWindow().setBackgroundDrawableResource(android.R.color.black);
            getWindow().setPreferMinimalPostProcessing(true);  // a TV's game mode
            Lossless.ask(getWindow(), activity.lossless.mode(getDisplay()));
            final SurfaceView picture = new SurfaceView(getContext());
            holder = picture.getHolder();
            holder.addCallback(this);
            size();
            all = new FrameLayout(getContext());
            all.addView(picture);
            setContentView(all);
            final WindowInsetsController c = getWindow().getInsetsController();
            if (c == null) return;
            c.hide(WindowInsets.Type.systemBars());
            c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
        }

        private void size() {
            final Display.Mode m = getDisplay().getMode();
            final int lines = activity.surfaceLines(m.getPhysicalHeight());
            holder.setFixedSize(m.getPhysicalWidth() * lines / m.getPhysicalHeight(), lines);
        }

        @Override
        public void surfaceCreated(SurfaceHolder h) {}

        @Override
        public void surfaceChanged(SurfaceHolder h, int format, int width, int height) {
            surface = h.getSurface();
            Log.i("superpaperflip", "picture on the TV: " + width + "x" + height + ", " + getDisplay().getMode());
            if (window == this) activity.tvShown();
        }

        @Override
        public void surfaceDestroyed(SurfaceHolder h) {
            surface = null;
            if (window == this) activity.tvShown();
        }
    }
}
