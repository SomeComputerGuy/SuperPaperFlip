package io.github.somecomputerguy.superpaperflip;

import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Typeface;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;

import java.util.List;
import java.util.function.Supplier;

/** The performance line over the game. A finger drags it to another place. */
final class PerfView extends View {
    private static final long EVERY_MS = 1000;
    private static final String X = "perf_line_x", Y = "perf_line_y", ON_PAGE = "_page";
    private static final int ROWS = 3;
    private static final float LINE = 1.3f;  // the height of a row, in text sizes

    private final SharedPreferences prefs;
    private final Supplier<List<String>> settings;
    private final PerfStats stats;
    private final Paint words = new Paint(Paint.ANTI_ALIAS_FLAG), box = new Paint(Paint.ANTI_ALIAS_FLAG);
    private List<String> rows = List.of();
    boolean onPage;  // of the second screen: it has a place of its own there, and more than one row
    private float size, dragX, dragY;
    private final Runnable look = this::look;

    PerfView(Context c, SharedPreferences prefs, Supplier<List<String>> settings) {
        super(c);
        this.prefs = prefs;
        this.settings = settings;
        stats = new PerfStats(c);
        words.setTypeface(Typeface.DEFAULT);
        words.setFontFeatureSettings("tnum");
        words.setColor(0xF2FFFFFF);
        box.setColor(0x8C000000);
        setLayoutParams(new FrameLayout.LayoutParams(0, 0));
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
    }

    static void forgetPlace(SharedPreferences prefs) { prefs.edit().remove(X).remove(Y).remove(X + ON_PAGE).remove(Y + ON_PAGE).apply(); }

    private String key(String name) { return onPage ? name + ON_PAGE : name; }

    void resetAverage() { stats.resetAverage(); }

    @Override protected void onWindowVisibilityChanged(int visibility) {
        super.onWindowVisibilityChanged(visibility);
        removeCallbacks(look);
        if (visibility == VISIBLE) post(look);
    }

    @Override protected void onDetachedFromWindow() {
        super.onDetachedFromWindow();
        removeCallbacks(look);
    }

    private void look() {
        removeCallbacks(look);
        postDelayed(look, EVERY_MS);
        stats.update();
        show();
    }

    void show() {
        if (!(getParent() instanceof View)) return;
        final int items = prefs.getInt("perf_items", PerfLine.USUAL);
        final String line = PerfLine.text(items, stats.gameFps, stats.avgFps, stats.shownFps, stats.frameMs, stats.frameMaxMs, Math.round(stats.width) + "×" + Math.round(stats.height),
                stats.cpuPercent, stats.gpuPercent, stats.cpuTemp, stats.gpuTemp, stats.batteryTemp, stats.batteryPercent, stats.batteryWatts,
                (items & PerfLine.SETTINGS) != 0 ? settings.get() : null);
        final float w = ((View) getParent()).getWidth(), h = ((View) getParent()).getHeight();
        if (w <= 0 || h <= 0) return;
        words.setTextSize(size = PerfLine.textSize(w, h));
        rows = onPage ? PerfLine.rows(line, words::measureText, w * 0.97f - size, ROWS) : List.of(line);
        words.setTextSize(size = PerfLine.fitSize(size, longest(), w));
        final ViewGroup.LayoutParams p = getLayoutParams();
        final int wide = line.isEmpty() ? 0 : (int) Math.ceil(longest() + size), high = line.isEmpty() ? 0 : (int) Math.ceil(size * (0.2f + LINE * rows.size()));
        if (p.width != wide || p.height != high) {
            p.width = wide;
            p.height = high;
            setLayoutParams(p);
        }
        final float x = prefs.getFloat(key(X), -1), y = prefs.getFloat(key(Y), -1);
        if (dragX == 0) place(x < 0 ? (w - wide) / 2 : x * w, x < 0 ? size / 4 : y * h);
        invalidate();
    }

    private float longest() {
        float all = 0;
        for (String r : rows) all = Math.max(all, words.measureText(r));
        return all;
    }

    private void place(float x, float y) {
        final View all = (View) getParent();
        final ViewGroup.LayoutParams p = getLayoutParams();
        setX(Math.max(0, Math.min(all.getWidth() - p.width, x)));
        setY(Math.max(0, Math.min(all.getHeight() - p.height, y)));
    }

    @Override protected void onDraw(Canvas c) {
        c.drawRoundRect(0, 0, getWidth(), getHeight(), size * 0.3f, size * 0.3f, box);
        float y = getHeight() / 2f - (words.ascent() + words.descent()) / 2 - size * LINE * (rows.size() - 1) / 2;
        for (String r : rows) {
            c.drawText(r, (getWidth() - words.measureText(r)) / 2, y, words);
            y += size * LINE;
        }
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        final View all = (View) getParent();
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                dragX = e.getRawX() - getX();
                dragY = e.getRawY() - getY();
                return true;
            case MotionEvent.ACTION_MOVE:
                place(e.getRawX() - dragX, e.getRawY() - dragY);
                return true;
            case MotionEvent.ACTION_UP:
                prefs.edit().putFloat(key(X), getX() / all.getWidth()).putFloat(key(Y), getY() / all.getHeight()).apply();
                dragX = 0;
                return true;
            case MotionEvent.ACTION_CANCEL:
                dragX = 0;
                return true;
            default:
                return true;
        }
    }
}
