package io.github.somecomputerguy.superpaperflip;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.ColorFilter;
import android.graphics.Paint;
import android.graphics.PixelFormat;
import android.graphics.RectF;
import android.graphics.drawable.Drawable;
import android.widget.ProgressBar;

final class ArtProgressBar extends ProgressBar {
    private static final float GLIDE_MS = 250, NEAR = 4;
    private final float maxWidth;

    ArtProgressBar(Context c) {
        super(c, null, android.R.attr.progressBarStyleHorizontal);
        maxWidth = 380 * c.getResources().getDisplayMetrics().density;
        setProgressDrawable(new Art(c));
    }

    @Override protected synchronized void onMeasure(int wSpec, int hSpec) {
        int w = BarArt.width(MeasureSpec.getSize(wSpec), maxWidth);
        setMeasuredDimension(w, BarArt.height(w));
    }

    /** For the next picture of its page. */
    void move() { ((Art) getProgressDrawable()).move(); }

    static float glide(float from, float to, float ms) {
        float left = (to - from) * (float) Math.exp(-ms / GLIDE_MS);
        return Math.abs(left) < NEAR ? to : to - left;
    }

    static final class Art extends Drawable {
        private final Bitmap track, fill, head;
        private final Paint paint = new Paint(Paint.FILTER_BITMAP_FLAG | Paint.ANTI_ALIAS_FLAG);
        private float shown;
        private int target;
        private float last;
        private boolean flies;

        Art(Context c) {
            track = BitmapFactory.decodeResource(c.getResources(), R.drawable.progress_track);
            fill = BitmapFactory.decodeResource(c.getResources(), R.drawable.progress_fill);
            head = BitmapFactory.decodeResource(c.getResources(), R.drawable.progress_head);
        }

        void move() {
            if (shown != target || flies) invalidateSelf();
        }

        @Override public void draw(Canvas cv) {
            if (shown != target) {
                float now = PageMotion.seconds();
                shown = glide(shown, target, 1000 * (now - last));
                last = now;
            }
            int level = Math.round(shown);
            android.graphics.Rect b = getBounds();
            float s = b.width() / BarArt.W, top = BarArt.trackTop();
            cv.save();
            cv.translate(b.left, b.top);
            cv.scale(s, s);
            cv.drawBitmap(track, null, new RectF(BarArt.PAD_X, top, BarArt.PAD_X + BarArt.TRACK_W, top + BarArt.TRACK_H), paint);
            cv.save();
            cv.clipRect(BarArt.PAD_X + BarArt.GROOVE_L, top + BarArt.GROOVE_T, BarArt.PAD_X + BarArt.GROOVE_R, top + BarArt.GROOVE_B);
            float fx = fill.getWidth() / BarArt.FILL_PX_W, fy = fill.getHeight() / BarArt.FILL_PX_H;
            for (float[] q : BarArt.fill(level))
                cv.drawBitmap(fill, new android.graphics.Rect(Math.round(q[0] * fx), Math.round(q[1] * fy), Math.round(q[2] * fx), Math.round(q[3] * fy)),
                        new RectF(q[4], q[5], q[6], q[7]), paint);
            cv.restore();
            float hx = BarArt.edge(level), hy = BarArt.headCentreY(), r = BarArt.HEAD / 2;
            flies = PageScene.dash(cv, PageMotion.seconds(), hx, hy, BarArt.DASH);
            if (!flies) cv.drawBitmap(head, null, new RectF(hx - r, hy - r, hx + r, hy + r), paint);
            cv.restore();
        }

        @Override protected boolean onLevelChange(int l) {
            if (shown == target) last = PageMotion.seconds();
            target = l;
            if (shown == 0 || l < shown) shown = l;
            invalidateSelf();
            return true;
        }

        @Override public void setAlpha(int a) { paint.setAlpha(a); }

        @Override public void setColorFilter(ColorFilter f) { paint.setColorFilter(f); }

        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }
}
