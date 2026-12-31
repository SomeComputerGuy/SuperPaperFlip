package io.github.somecomputerguy.superpaperflip;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Picture;
import android.graphics.Rect;
import android.graphics.RectF;
import android.os.SystemClock;
import android.view.Choreographer;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewTreeObserver;
import android.view.WindowInsets;
import java.util.ArrayList;
import java.util.List;

/** What moves on the pages, in the menu and on the second screen: one pacer for each of them, which gives all of its parts the time of the same picture. */
final class PageMotion {
    static final int FADE_MS = 400;
    private static final int FPS = 60, READ_MS = 2000;
    private static final long START = System.nanoTime(), PACE_SLACK = 1_000_000, OLD = 100_000_000;
    private static long picture = START;

    private PageMotion() {}

    /** The time of the picture that is drawn now. */
    static float seconds() {
        long now = System.nanoTime();
        if (now - picture > OLD) picture = now;
        return (picture - START) / 1e9f;
    }

    /** When the next picture is due if this one, at `now`, is drawn; -1: it comes too early. */
    static long pace(long next, long now, long period) {
        if (now < next - PACE_SLACK) return -1;
        return now - next > period ? now + period : next + period;
    }

    /** move() is called for each picture while the view is on a screen: not behind other apps, whose dialogs are not stopped. */
    abstract static class Pacer extends View implements Choreographer.FrameCallback {
        private long next;
        private boolean runs;

        Pacer(Context c) { super(c); }

        abstract void move();

        private void run(boolean on) {
            if (on == runs) return;
            runs = on;
            if (on) Choreographer.getInstance().postFrameCallback(this);
            else Choreographer.getInstance().removeFrameCallback(this);
        }

        @Override
        public final void onVisibilityAggregated(boolean visible) {
            super.onVisibilityAggregated(visible);
            run(visible);
        }

        @Override
        protected void onDetachedFromWindow() {
            run(false);
            super.onDetachedFromWindow();
        }

        @Override
        public void doFrame(long now) {
            if (!runs) return;
            Choreographer.getInstance().postFrameCallback(this);
            long at = pace(next, now, 1_000_000_000L / FPS);
            if (at < 0) return;
            next = at;
            picture = now;
            move();
        }
    }

    /** The first page of the app waits a moment for the opened game's own picture, so that ours does not flash before it. */
    static void await(View window) {
        long readBy = SystemClock.uptimeMillis() + READ_MS;
        window.getViewTreeObserver().addOnPreDrawListener(new ViewTreeObserver.OnPreDrawListener() {
            @Override
            public boolean onPreDraw() {
                if (!PageScene.there() && !Native.sceneFailed() && SystemClock.uptimeMillis() < readBy) {
                    window.postInvalidateOnAnimation();
                    return false;
                }
                window.getViewTreeObserver().removeOnPreDrawListener(this);
                return true;
            }
        });
    }

    /** A page as it looks now, over what it becomes; it fades. */
    private static void fade(ViewGroup page) {
        Picture was = new Picture();
        page.draw(was.beginRecording(page.getWidth(), page.getHeight()));
        was.endRecording();
        View over = new View(page.getContext()) {
            @Override protected void onDraw(Canvas canvas) { canvas.drawPicture(was); }
        };
        over.setElevation(2);  // above the mark and what flies in front
        page.addView(over, new ViewGroup.LayoutParams(-1, -1));
        over.animate().alpha(0).setDuration(FADE_MS).withEndAction(() -> page.removeView(over));
    }

    /** The game's own picture on a page, above the banner, whose place it takes. It moves the page. */
    static final class Stage extends Pacer {
        private static int keptWide, keptTall, keptCard;  // the last page: the next one begins in its shape
        private static List<RectF> keptCorners = new ArrayList<>();

        private final View banner;
        private final List<RectF> before = keptCorners;
        private final int beforeWide = keptWide, beforeTall = keptTall, beforeCard = keptCard;
        private boolean shown, drawn;
        View slot, card;  // the card's room below the banner's title
        Mark mark;
        View front;
        ArtProgressBar bar;
        final View[] buttons = new View[2];  // in the corners, at the left and at the right; null: none

        Stage(Context c, View banner) {
            super(c);
            this.banner = banner;
        }

        /** How high the card is at least: a page of work is no lower than the one before, whatever question came between them. */
        int leastCard() { return bar != null && PageScene.there() && getWidth() == beforeWide && getHeight() == beforeTall ? beforeCard : 0; }

        @Override
        void move() {
            if (!shown && PageScene.there()) begin();
            if (shown) {
                place();
                invalidate();
                front.invalidate();
            }
            if (mark != null) mark.move();
            if (bar != null) bar.move();
        }

        private void begin() {
            if (card.getHeight() == 0) return;
            ViewGroup page = (ViewGroup) getParent();
            if (drawn) fade(page);
            shown = true;
            banner.setVisibility(INVISIBLE);
            Lettering.on(page);  // the first page of a disc begins without it, and so do the dialogs over it
            MainActivity.letterDialogs();
        }

        private void place() {
            List<RectF> taken = new ArrayList<>();
            for (View b : buttons) if (b != null) taken.add(new RectF(b.getLeft(), b.getTop(), b.getRight(), b.getBottom()));
            List<RectF> own = new ArrayList<>(taken);
            if (getWidth() == beforeWide && getHeight() == beforeTall)
                for (RectF r : before) if (!taken.contains(r)) taken.add(r);
            WindowInsets in = getRootWindowInsets();
            if (in != null && in.getDisplayCutout() != null)
                for (Rect r : in.getDisplayCutout().getBoundingRects()) taken.add(new RectF(r));
            float[] all = new float[4 * taken.size()];
            for (int i = 0; i < taken.size(); i++) {
                RectF r = taken.get(i);
                all[4 * i] = r.left;
                all[4 * i + 1] = r.top;
                all[4 * i + 2] = r.width();
                all[4 * i + 3] = r.height();
            }
            float top = Native.placeScene(getWidth(), getHeight(), AppDensity.side(getContext(), getWidth(), getHeight()), all, card.getWidth(), card.getHeight());
            slot.setTranslationY(Math.round(top) - slot.getTop() - card.getTop());
            if (bar != null) keptCard = card.getHeight();
            else if (getWidth() != keptWide || getHeight() != keptTall) keptCard = 0;
            keptWide = getWidth();
            keptTall = getHeight();
            keptCorners = own;
        }

        private final ViewTreeObserver.OnPreDrawListener first = () -> {
            if (!drawn) move();
            return true;
        };

        @Override
        protected void onAttachedToWindow() {
            super.onAttachedToWindow();
            getViewTreeObserver().addOnPreDrawListener(first);
        }

        @Override
        protected void onDetachedFromWindow() {
            getViewTreeObserver().removeOnPreDrawListener(first);
            super.onDetachedFromWindow();
        }

        @Override
        protected void onDraw(Canvas canvas) {
            drawn = true;
            if (shown) PageScene.draw(PageScene.PAGES, canvas, seconds());
        }
    }

    /** What of the game's own picture flies in front of everything on a page. */
    static View front(Context c, Stage stage) {
        View v = new View(c) {
            @Override protected void onDraw(Canvas canvas) { if (stage.shown) PageScene.front(canvas); }
        };
        v.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        return stage.front = v;
    }

    /** Four corners round the button that is selected, above everything on the page. */
    static final class Mark extends View {
        private static final float SIZE = 0.42f, SWING = 0.12f, PERIOD = 0.8f;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF at = new RectF(), line = new RectF();
        private final int[] place = new int[2];
        private final float d;
        private boolean marks;

        Mark(Context c) {
            super(c);
            d = c.getResources().getDisplayMetrics().density;
            setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        }

        void move() {
            boolean was = marks;
            if ((marks = find()) || was) invalidate();
        }

        private boolean find() {
            ViewGroup page = (ViewGroup) getParent();
            View v = page.findFocus();
            if (v == null || !v.isClickable() || !v.isShown() || v.getWidth() == 0) return false;
            v.getLocationInWindow(place);  // (offsetDescendantRectToMyCoords leaves out that the card is moved)
            int x = place[0], y = place[1];
            page.getLocationInWindow(place);
            at.set(x - place[0], y - place[1], x - place[0] + v.getWidth(), y - place[1] + v.getHeight());
            at.inset(-8 * d, -5 * d);
            return true;
        }

        @Override
        protected void onDraw(Canvas canvas) {
            if (!marks) return;
            float w = at.width(), h = at.height(), size = (w < 2 * h ? 0.7f * h : Math.min(h, w / 3)) * SIZE;
            float in = size * SWING * (0.5f - 0.5f * (float) Math.sin(seconds() * 2 * Math.PI / PERIOD)), rim = 0.09f * size;
            for (int edge = 1; edge >= 0; edge--) {
                float less = (1 - edge) * rim, thick = 0.4f * size - 2 * less, length = size - 2 * less;
                paint.setColor(edge == 1 ? 0xFF0B1A0B : 0xFFF0C850);
                for (int i = 0; i < 4; i++) {
                    float wx = i % 2 == 1 ? -1 : 1, wy = i > 1 ? -1 : 1, x = (wx < 0 ? at.right : at.left) + wx * (in + less), y = (wy < 0 ? at.bottom : at.top) + wy * (in + less);
                    draw(canvas, x, y, x + wx * length, y + wy * thick, thick / 2);
                    draw(canvas, x, y, x + wx * thick, y + wy * length, thick / 2);
                }
            }
        }

        private void draw(Canvas canvas, float x0, float y0, float x1, float y1, float round) {
            line.set(Math.min(x0, x1), Math.min(y0, y1), Math.max(x0, x1), Math.max(y0, y1));
            canvas.drawRoundRect(line, round, round, paint);
        }
    }
}
