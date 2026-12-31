package io.github.somecomputerguy.superpaperflip;

import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.view.MotionEvent;
import android.view.View;
import android.widget.FrameLayout;

/** The buttons on the screen (kTouchLayout in runtime/src/input/layout.h), and the one that opens the options. A finger beside them
 *  points at the picture. */
final class TouchView extends FrameLayout {
    private static final int NOBODY = -1;
    private static final float WIDE = 1.6f;  // the button of the options, for its height
    private static final float REACH = 1.15f;  // a finger may be this much further from the middle than the edge

    private final float[] places = Native.touchPlaces();
    private final String[] labels = Native.touchLabels();
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private int held, pointing = NOBODY;
    private final boolean touchable;
    private boolean shown, buzz;
    private final Rumble rumble;
    private int mode;
    private float size;
    private final View menu;
    private final Runnable changed;

    /** The button that opens the options; what the picture has beside its ring lies outside the button's height. */
    private static final class MenuButton extends View {
        private static final float RING = 256f / 356;  // the ring's part of the picture's width
        private static final float RING_SIZE = 0.93f;  // of the button's height
        private final Paint clear = new Paint(Paint.ANTI_ALIAS_FLAG), art = new Paint(Paint.FILTER_BITMAP_FLAG);

        private final Bitmap picture;

        MenuButton(MainActivity a) {
            super(a);
            picture = BitmapFactory.decodeResource(a.getResources(), R.drawable.ctl_menu_overlay);
            setContentDescription(a.getString(R.string.menu_button_settings));
            art.setAlpha(153);
        }

        @Override
        protected void drawableStateChanged() {
            super.drawableStateChanged();
            invalidate();
        }

        @Override
        protected void onDraw(Canvas c) {
            float x = getWidth() / 2f, y = getHeight() / 2f, r = Math.min(x, y);
            clear.setColor(isPressed() ? 0xA0303030 : 0x73303030);
            c.drawCircle(x, y, r, clear);
            GameUi.drawFit(c, picture, x, y, 2 * r * RING_SIZE / RING, art);
        }
    }

    /** `changed`: they are shown or hidden */
    TouchView(MainActivity a, Runnable changed) {
        super(a);
        rumble = a.rumble();
        this.changed = changed;
        setWillNotDraw(false);
        touchable = a.getPackageManager().hasSystemFeature(PackageManager.FEATURE_TOUCHSCREEN);
        paint.setTextAlign(Paint.Align.CENTER);
        menu = new MenuButton(a);
        menu.setOnClickListener(v -> a.openOptions());
        menu.setFocusable(false);
        addView(menu, new LayoutParams(0, 0));
        look(a.prefs, a.tv);
    }

    /** what the options say of them */
    void look(SharedPreferences p, boolean tv) {
        mode = OnscreenControls.mode(p, tv);
        buzz = p.getBoolean("touch_buzz", false);
        size = OnscreenControls.SIZES[OnscreenControls.size(p)] / 100f;
        shown = !(touchable && mode != OnscreenControls.NEVER);
        show(!shown);
        placeMenu();
        invalidate();
    }

    /** They hide while the player uses a controller, unless the player wants them always or never. */
    void show(boolean on) {
        on = touchable && mode != OnscreenControls.NEVER && (on || mode == OnscreenControls.ALWAYS);
        if (shown == on) return;
        shown = on;
        changed.run();
        menu.setVisibility(on ? VISIBLE : GONE);
        invalidate();
    }

    @Override
    protected void onSizeChanged(int w, int h, int ow, int oh) {
        super.onSizeChanged(w, h, ow, oh);
        placeMenu();
    }

    private void placeMenu() {
        float w = getWidth(), h = getHeight(), d = getResources().getDisplayMetrics().density, wide = Math.min(w, h * 16 / 9), tall = wide * 9 / 16;
        if (w <= 0 || h <= 0) return;
        float high = Math.max(Math.min(w, h) * 0.6f / 7, 40 * d);
        float[] box = MenuRules.button(w, h, new float[] {(w - wide) / 2, (h - tall) / 2, wide, tall}, high, 28 * d, WIDE);
        if (coversOne(box)) box = MenuRules.button(w, h, new float[] {0, 0, w, h}, high, 28 * d, WIDE);
        LayoutParams lp = new LayoutParams((int) (box[2] - box[0]), (int) (box[3] - box[1]));
        lp.leftMargin = (int) box[0];
        lp.topMargin = (int) box[1];
        post(() -> menu.setLayoutParams(lp));
    }

    private boolean coversOne(float[] b) {
        for (int i = 0; i < labels.length; i++)
            if (Math.hypot(Math.max(0, Math.max(b[0] - x(i), x(i) - b[2])), Math.max(0, Math.max(b[1] - y(i), y(i) - b[3]))) < radius(i)) return true;
        return false;
    }

    // a smaller or larger layout keeps to the corners
    private float x(int i) { return (places[3 * i] < 0 ? getWidth() : 0) + places[3 * i] * size * getHeight(); }

    private float y(int i) {
        float up = places[3 * i + 1];
        return (up > 0.8f ? (1 - up) * size : 1 - up * size) * getHeight();
    }

    private float radius(int i) { return places[3 * i + 2] * size * getHeight(); }

    private int at(float x, float y) {
        int found = 0;
        for (int i = 0; shown && i < labels.length; i++)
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
        if (started) show(true);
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

    boolean shown() { return shown; }

    private void hold(int now) {
        if (now == held) return;
        if ((now & ~held) != 0 && buzz) rumble.tap();
        held = now;
        Native.setTouchButtons(now);
        invalidate();
    }
}
