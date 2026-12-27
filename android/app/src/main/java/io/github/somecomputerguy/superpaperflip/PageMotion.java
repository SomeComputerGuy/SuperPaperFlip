package io.github.somecomputerguy.superpaperflip;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Rect;
import android.graphics.RectF;
import android.os.SystemClock;
import android.view.View;
import android.view.ViewGroup;
import android.widget.ImageView;

/** What moves on the pages, as on computers (runtime/src/ui/setup_page.cpp): the banner drifts, sheets of paper rise beside
 *  its title. Once a game is open its own picture (PageScene) takes their place. */
final class PageMotion {
    static final float CLOSER = 1.02f;
    static final int SHEETS = 7, EVERY_MS = 33;  // 30 pictures a second: the processor belongs to the preparation
    private static final long START = SystemClock.uptimeMillis();
    private static final double TURN = 2 * Math.PI;

    private PageMotion() {}

    static float seconds() { return (SystemClock.uptimeMillis() - START) / 1000f; }

    /** The place of the banner, {scale, x, y} as BannerFit gives it, at a time. */
    static float[] drift(float[] p, float t) {
        float sx = BannerFit.IMAGE_W * p[0] * (CLOSER - 1) / 2, sy = BannerFit.IMAGE_H * p[0] * (CLOSER - 1) / 2;
        return new float[] {p[0] * CLOSER, p[1] - sx + sx * (float) Math.sin(t * TURN / 23), p[2] - sy + sy * (float) Math.sin(t * TURN / 17)};
    }

    /** The corners of sheet `i` at one side, x and y in turn, and whether its front is seen; null: no room there. */
    static float[] sheet(int side, int i, float w, float h, float left, float right, float d, float t) {
        float own = i * 2 + side, size = (16 + 5 * (own * 1.7f % 3)) * d, all = h + 4 * size, from = side == 1 ? right : 0, room = side == 1 ? w - right : left;
        if (room < 4 * size) return null;
        float speed = 26 * d * (0.7f + 0.15f * (own % 4)), at = (t * speed + all * i / SHEETS + all * 0.07f * side) % all;
        float x = from + 2 * size + (room - 4 * size) * (own * 0.381966f % 1) + size * 0.4f * (float) Math.sin(t * 0.5 + own), y = h + 2 * size - at;
        float flat = (float) Math.cos(TURN * (t * 0.22 + own * 0.13)), lean = 0.35f * (float) Math.sin(t * 0.4 + own);
        float sn = (float) Math.sin(lean), cs = (float) Math.cos(lean), a = size / 2 * flat, b = size * 0.65f;
        return new float[] {x - a * cs + b * sn, y - a * sn - b * cs, x + a * cs + b * sn, y + a * sn - b * cs,
                x + a * cs - b * sn, y + a * sn + b * cs, x - a * cs - b * sn, y - a * sn + b * cs, flat > 0 ? 1 : 0};
    }

    /** Between the banner and the card; it moves both. */
    static final class Sheets extends View {
        private final ImageView banner;
        private final Matrix matrix = new Matrix();
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path path = new Path();
        private final float[] at = new float[8];
        final View[] corners = new View[2];  // the buttons at the left and at the right, null: none
        View slot, card;  // the card's room below the banner's title
        private float[] place;
        private boolean lettered;
        private boolean moved;  // since the page has its size

        Sheets(Context c, ImageView banner) {
            super(c);
            this.banner = banner;
        }

        void place(float[] p) {
            place = p;
            moved = false;
        }

        private void move(float t) {
            float[] p = drift(place, t);
            float art = p[0] * BannerFit.IMAGE_W / banner.getDrawable().getIntrinsicWidth();
            matrix.setScale(art, art);
            matrix.postTranslate(p[1], p[2]);
            banner.setImageMatrix(matrix);
            moved = true;
            float shown = PageScene.shown(t);
            if (shown > 0 && !lettered) {
                lettered = true;  // the first page of a disc begins without it
                Lettering.on(getRootView());
            }
            banner.setVisibility(shown < 1 ? VISIBLE : INVISIBLE);
            if (shown == 0) {
                slot.setTranslationY(0);
                return;
            }
            for (int i = 0; i < 2; i++) {
                View c = corners[i];
                for (int k = 0; k < 4; k++) at[i * 4 + k] = c == null ? 0 : k == 0 ? c.getLeft() : k == 1 ? c.getTop() : k == 2 ? c.getWidth() : c.getHeight();
            }
            float top = Native.placeScene(getWidth(), getHeight(), at, card.getWidth(), card.getHeight());
            slot.setTranslationY((top - slot.getTop() - card.getTop()) * shown * shown * (3 - 2 * shown));
        }

        private final android.view.ViewTreeObserver.OnPreDrawListener first = () -> {
            if (place != null && !moved && card.getHeight() > 0) move(seconds());
            return true;
        };

        @Override
        protected void onAttachedToWindow() {
            super.onAttachedToWindow();
            getViewTreeObserver().addOnPreDrawListener(first);
        }

        @Override
        protected void onDraw(Canvas canvas) {
            if (place == null) return;
            float t = seconds(), left = BannerFit.TITLE_L * place[0] + place[1], right = BannerFit.TITLE_R * place[0] + place[1];
            float d = Math.max(0.25f, Math.min(getWidth() / 832f, getHeight() / 468f)), shown = moved ? PageScene.shown(t) : 0;
            for (int side = 0; side < 2 && shown < 1; side++)
                for (int i = 0; i < SHEETS; i++) {
                    float[] s = sheet(side, i, getWidth(), getHeight(), left, right, d, t);
                    if (s == null) continue;
                    path.rewind();
                    path.moveTo(s[0], s[1]);
                    for (int k = 2; k < 8; k += 2) path.lineTo(s[k], s[k + 1]);
                    path.close();
                    paint.setColor(s[8] > 0 ? 0x70FFFFFF : 0x70BFE6F5);
                    canvas.drawPath(path, paint);
                }
            if (shown > 0) PageScene.draw(PageScene.PAGES, canvas, t, shown);
            postDelayed(next, EVERY_MS);
        }

        private final Runnable next = () -> {
            if (!isAttachedToWindow() || place == null) return;
            move(seconds());
            invalidate();
        };

        @Override
        protected void onDetachedFromWindow() {
            removeCallbacks(next);
            getViewTreeObserver().removeOnPreDrawListener(first);
            super.onDetachedFromWindow();
        }
    }

    /** Four corners round the button that is selected, above everything on the page. */
    static final class Mark extends View {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Rect at = new Rect();
        private final int[] place = new int[2];
        private final RectF bar = new RectF();
        private final float d;

        Mark(Context c) {
            super(c);
            d = c.getResources().getDisplayMetrics().density;
            setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        }

        @Override
        protected void onAttachedToWindow() {
            super.onAttachedToWindow();
            getViewTreeObserver().addOnGlobalFocusChangeListener(moved);
        }

        @Override
        protected void onDetachedFromWindow() {
            getViewTreeObserver().removeOnGlobalFocusChangeListener(moved);
            super.onDetachedFromWindow();
        }

        private final android.view.ViewTreeObserver.OnGlobalFocusChangeListener moved = (was, now) -> invalidate();

        @Override
        protected void onDraw(Canvas canvas) {
            ViewGroup page = (ViewGroup) getParent();
            View v = page.findFocus();
            if (v == null || !v.isClickable() || !v.isShown() || v.getWidth() == 0) return;
            v.getLocationInWindow(place);  // (offsetDescendantRectToMyCoords leaves out that the card is moved)
            int x = place[0], y = place[1];
            page.getLocationInWindow(place);
            at.set(x - place[0], y - place[1], x - place[0] + v.getWidth(), y - place[1] + v.getHeight());
            float out = (5 + 1.5f * (float) Math.sin(seconds() * TURN / 1.6)) * d, l = at.left - out, t = at.top - out, r = at.right + out, b = at.bottom + out;
            float arm = Math.min(16 * d, Math.min(r - l, b - t) * 0.35f);
            for (int rim = 1; rim >= 0; rim--) {
                float more = rim * 1.5f * d, thick = 3.5f * d + 2 * more, length = arm + 2 * more;
                paint.setColor(rim == 1 ? 0xFF0B1A0B : 0xFFF0C850);
                for (int i = 0; i < 4; i++) {
                    float cx = i % 2 == 1 ? r + more : l - more, cy = i > 1 ? b + more : t - more, wx = i % 2 == 1 ? -1 : 1, wy = i > 1 ? -1 : 1;
                    draw(canvas, cx, cy, cx + wx * length, cy + wy * thick, thick / 2);
                    draw(canvas, cx, cy, cx + wx * thick, cy + wy * length, thick / 2);
                }
            }
            postInvalidateDelayed(EVERY_MS);
        }

        private void draw(Canvas canvas, float x0, float y0, float x1, float y1, float round) {
            bar.set(Math.min(x0, x1), Math.min(y0, y1), Math.max(x0, x1), Math.max(y0, y1));
            canvas.drawRoundRect(bar, round, round, paint);
        }
    }
}
