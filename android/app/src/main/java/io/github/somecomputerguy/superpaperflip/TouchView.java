package io.github.somecomputerguy.superpaperflip;

import android.content.Context;
import android.content.pm.PackageManager;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.view.MotionEvent;
import android.view.View;

/** The buttons on the screen (kTouchLayout in runtime/src/input/layout.h). A finger beside them points at the picture. */
final class TouchView extends View {
    private static final int NOBODY = -1;
    private static final float REACH = 1.15f;  // a finger may be this much further from the middle than the edge

    private final float[] places = Native.touchPlaces();
    private final String[] labels = Native.touchLabels();
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private int held, pointing = NOBODY;
    private final boolean touchable;
    private boolean shown;

    TouchView(Context c) {
        super(c);
        shown = touchable = c.getPackageManager().hasSystemFeature(PackageManager.FEATURE_TOUCHSCREEN);
        paint.setTextAlign(Paint.Align.CENTER);
    }

    /** They hide while the player uses a controller, and on a TV. */
    void show(boolean on) {
        on &= touchable;
        if (shown == on) return;
        shown = on;
        invalidate();
    }

    private float x(int i) { return (places[3 * i] < 0 ? getWidth() : 0) + places[3 * i] * getHeight(); }
    private float y(int i) { return (1 - places[3 * i + 1]) * getHeight(); }
    private float radius(int i) { return places[3 * i + 2] * getHeight(); }

    private int at(float x, float y) {
        int found = 0;
        for (int i = 0; i < labels.length; i++)
            if (Math.hypot(x - x(i), y - y(i)) < radius(i) * REACH) found |= 1 << i;
        return found;
    }

    @Override
    protected void onDraw(Canvas canvas) {
        if (!shown) return;
        for (int i = 0; i < labels.length; i++) {
            final boolean down = (held >> i & 1) != 0;
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(down ? 0x90FFFFFF : 0x40000000);
            canvas.drawCircle(x(i), y(i), radius(i), paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(radius(i) * 0.05f);
            paint.setColor(0x90FFFFFF);
            canvas.drawCircle(x(i), y(i), radius(i), paint);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(down ? 0xC0000000 : 0xC0FFFFFF);
            paint.setTextSize(radius(i) * (labels[i].length() > 1 ? 0.7f : 1));
            canvas.drawText(labels[i], x(i), y(i) - (paint.ascent() + paint.descent()) / 2, paint);
        }
    }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        final int action = e.getActionMasked(), finger = e.getPointerId(e.getActionIndex());
        final boolean started = action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN;
        final boolean ended = action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_POINTER_UP;
        if (action == MotionEvent.ACTION_CANCEL) {
            release();
            return true;
        }
        if (started && !shown) show(true);
        if (started && pointing == NOBODY && at(e.getX(e.getActionIndex()), e.getY(e.getActionIndex())) == 0) pointing = finger;
        int now = 0;
        for (int i = 0; i < e.getPointerCount(); i++) {
            final boolean gone = ended && i == e.getActionIndex();
            if (e.getPointerId(i) == pointing) {
                Native.setPointer(!gone, e.getX(i) / getWidth(), e.getY(i) / getHeight());
                if (gone) pointing = NOBODY;
            } else if (!gone) {
                now |= at(e.getX(i), e.getY(i));
            }
        }
        hold(now);
        return true;
    }

    void release() {
        if (pointing != NOBODY) Native.setPointer(false, 0, 0);
        pointing = NOBODY;
        hold(0);
    }

    private void hold(int now) {
        if (now == held) return;
        held = now;
        Native.setTouchButtons(now);
        invalidate();
    }
}
