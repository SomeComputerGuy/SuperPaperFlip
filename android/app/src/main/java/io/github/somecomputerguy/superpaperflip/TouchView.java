package io.github.somecomputerguy.superpaperflip;

import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.view.MotionEvent;
import android.view.View;
import android.widget.FrameLayout;

import java.util.ArrayList;
import java.util.List;

/** The buttons on the screen (kTouchLayout in runtime/src/input/layout.h), and the one that opens the options. A finger beside them
 *  points at the picture, or steers if the directions come to it (the flexible style). The left mouse button always points. */
final class TouchView extends FrameLayout {
    private static final int NOBODY = -1;
    private static final float WIDE = 1.6f;  // the button of the options, for its height
    private static final float REACH = 1.15f;  // a finger may be this much further from the middle than the edge

    private static final float REACH_TO_FIND = 1.35f;  // in the editor
    private static final float DEAD = 0.25f, ASKEW = 2.4f;  // of the directions: around the middle, and how far from one a push is another too
    private static final float STICK = 0.16f;  // the size of the one under the thumb, in heights of the screen
    private static final int WAYS = 4;  // the first ones of the layout: up, down, left, right
    static final float OPACITY = 0.56f;

    /** One button, or the four directions. */
    private static final class Control {
        final String key;
        final int bits;
        float px, py, size, alpha;  // the player's own place and look; not a number: the usual one
        boolean hidden;
        float x, y, r;

        Control(String key, int bits) {
            this.key = key;
            this.bits = bits;
            usual();
        }

        boolean ways() { return bits == (1 << WAYS) - 1; }

        void usual() {
            px = py = alpha = Float.NaN;
            size = 1;
            hidden = false;
        }

        boolean isUsual() { return Float.isNaN(px) && size == 1 && !hidden && Float.isNaN(alpha); }

        boolean at(float fx, float fy, float reach) { return Math.hypot(fx - x, fy - y) < r * reach; }
    }

    private final float[] places = Native.touchPlaces();
    private final String[] labels = Native.touchLabels();
    private final Control[] controls = new Control[labels.length - WAYS + 1];
    private final Control ways;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private int held, pointing = NOBODY;
    private int onMenu = NOBODY;  // a later finger on the button that opens the options: Android gives it to this view
    private int steering = NOBODY, steered;  // the finger on the directions, and which it presses
    private float steerX, steerY, pushX, pushY;  // their middle meanwhile, and the push, up to 1
    private final boolean touchable;
    private boolean shown, buzz, flexible, follows;
    private boolean used;  // the player's hand was on the screen last, not on a controller or a keyboard
    private final Rumble rumble;
    private int mode, menuPlace;
    private float size, opacity;
    private final View menu;
    private final Runnable mouse, changed;
    private final java.util.function.BooleanSupplier optionsOpen;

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

    /** `mouse`: it points; `changed`: they are shown or hidden, or the player's hand goes to the screen or away from it */
    TouchView(MainActivity a, Runnable mouse, Runnable changed) {
        super(a);
        rumble = a.rumble();
        this.mouse = mouse;
        this.changed = changed;
        optionsOpen = a::menuIsOpen;
        setWillNotDraw(false);
        touchable = a.getPackageManager().hasSystemFeature(PackageManager.FEATURE_TOUCHSCREEN);
        paint.setTextAlign(Paint.Align.CENTER);
        controls[0] = ways = new Control("ways", (1 << WAYS) - 1);
        for (int i = 1; i < controls.length; i++) controls[i] = new Control(labels[WAYS + i - 1], 1 << (WAYS + i - 1));
        menu = new MenuButton(a);
        menu.setOnClickListener(v -> a.openOptions());
        menu.setFocusable(false);
        addView(menu, new LayoutParams(0, 0));
        look(a.prefs, a.tv);
        used = shown;
    }

    /** what the options say of them */
    void look(SharedPreferences p, boolean tv) {
        mode = OnscreenControls.mode(p, tv);
        buzz = p.getBoolean("touch_buzz", false);
        size = OnscreenControls.SIZES[OnscreenControls.size(p)] / 100f;
        flexible = OnscreenControls.flexible(p);
        follows = p.getBoolean("stick_follows", true);
        opacity = Math.max(LEAST_OPACITY, Math.min(1, p.getFloat("onscreen_opacity", OPACITY)));
        menuPlace = OnscreenControls.menuPlace(p);
        read(OnscreenControls.layout(p));
        shown = touchable && mode != OnscreenControls.NEVER;
        setShown();
        layOut();
    }

    /** They hide while the player uses a controller, unless the player wants them always or never. */
    void use(boolean byTouch) {
        final boolean on = touchable && mode != OnscreenControls.NEVER && (byTouch || mode == OnscreenControls.ALWAYS), before = used;
        used = byTouch;
        if (shown == on && used == before) return;
        shown = on;
        setShown();
    }

    boolean used() { return used; }

    private void setShown() {
        changed.run();
        menu.setVisibility(shown ? VISIBLE : GONE);
        invalidate();
    }

    @Override
    protected void onSizeChanged(int w, int h, int ow, int oh) {
        super.onSizeChanged(w, h, ow, oh);
        layOut();
    }

    private void placeMenu() {
        float w = getWidth(), h = getHeight(), d = getResources().getDisplayMetrics().density, wide = Math.min(w, h * 16 / 9), tall = wide * 9 / 16;
        if (w <= 0 || h <= 0) return;
        float high = Math.max(Math.min(w, h) * 0.6f / 7, 40 * d);
        float[] box = MenuRules.button(w, h, new float[] {(w - wide) / 2, (h - tall) / 2, wide, tall}, high, 28 * d, WIDE);
        if (coversOne(box)) box = MenuRules.button(w, h, new float[] {0, 0, w, h}, high, 28 * d, WIDE);
        if (menuPlace > 0) box = MenuRules.place(menuPlace - 1, w, h, high * WIDE, high, this::coversOne);
        LayoutParams lp = new LayoutParams((int) (box[2] - box[0]), (int) (box[3] - box[1]));
        lp.leftMargin = (int) box[0];
        lp.topMargin = (int) box[1];
        post(() -> menu.setLayoutParams(lp));
    }

    private boolean coversOne(float[] b) {
        for (Control c : controls)
            if (usable(c) && Math.hypot(Math.max(0, Math.max(b[0] - c.x, c.x - b[2])), Math.max(0, Math.max(b[1] - c.y, c.y - b[3]))) < c.r) return true;
        return false;
    }

    /** where a press belongs to a button, with the reach around it */
    List<RectF> taken() {
        List<RectF> all = new ArrayList<>();
        if (!shown) return all;
        for (Control c : controls)
            if (usable(c)) all.add(new RectF(c.x - c.r * REACH, c.y - c.r * REACH, c.x + c.r * REACH, c.y + c.r * REACH));
        all.add(new RectF(menu.getLeft(), menu.getTop(), menu.getRight(), menu.getBottom()));
        return all;
    }

    private boolean usable(Control c) { return (!c.hidden || editing) && !(flexible && c.ways()); }

    private void layOut() {
        final int w = getWidth(), h = getHeight();
        if (w <= 0 || h <= 0) return;
        for (Control c : controls) {
            final int i = Integer.numberOfTrailingZeros(c.bits);
            c.x = c.ways() ? (x(2) + x(3)) / 2 : x(i);
            c.y = c.ways() ? (y(0) + y(1)) / 2 : y(i);
            c.r = (c.ways() ? (x(3) - x(2)) / 2 + radius(0) : radius(i)) * c.size;
            if (Float.isNaN(c.px)) continue;
            c.x = c.px * w;
            c.y = c.py * h;
        }
        placeMenu();
        invalidate();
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
        for (Control c : controls) if (shown && !c.ways() && usable(c) && c.at(x, y, REACH)) found |= c.bits;
        return found;
    }

    /** a finger that nothing else takes: is it for the directions? */
    private boolean steers(float x, float y) {
        if (!shown || steering != NOBODY) return false;
        if (flexible ? x >= getWidth() / 2f : !usable(ways) || !ways.at(x, y, REACH)) return false;
        steerX = flexible ? x : ways.x;
        steerY = flexible ? y : ways.y;
        return true;
    }

    private float steerSize() { return flexible ? STICK * size * getHeight() : ways.r; }

    private void steer(float x, float y) {
        final float r = steerSize(), far = (float) Math.hypot(x - steerX, y - steerY) / r;
        if (follows && far > REACH) {
            steerX = x - (x - steerX) / far * REACH;
            steerY = y - (y - steerY) / far * REACH;
        }
        final float in = Math.max(1, far) * r;
        pushX = (x - steerX) / in;
        pushY = (y - steerY) / in;
        final float dx = Math.abs(pushX), dy = Math.abs(pushY);
        steered = (dy > DEAD && dx < dy * ASKEW ? pushY < 0 ? 1 : 2 : 0) | (dx > DEAD && dy < dx * ASKEW ? pushX < 0 ? 4 : 8 : 0);
        invalidate();
    }

    private void letGo() {
        steering = NOBODY;
        steered = 0;
        pushX = pushY = 0;
        invalidate();
    }

    private void disc(Canvas c, float x, float y, float r, boolean down, int a, String label) {
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(down ? 0xFFFFFF : 0);
        paint.setAlpha(down ? a : a * 4 / 9);
        c.drawCircle(x, y, r, paint);
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(r * 0.05f);
        paint.setColor(0xFFFFFF);
        paint.setAlpha(a);
        c.drawCircle(x, y, r, paint);
        if (label == null) return;
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(down ? 0 : 0xFFFFFF);
        paint.setAlpha(Math.min(255, a * 4 / 3));
        paint.setTextSize(r * (label.length() > 1 ? 0.7f : 1));
        c.drawText(label, x, y - (paint.ascent() + paint.descent()) / 2, paint);
    }

    @Override
    protected void onDraw(Canvas canvas) {
        if (!shown && !editing) return;
        for (Control c : controls) {
            if (!usable(c)) continue;
            final int a = (int) (255 * (Float.isNaN(c.alpha) ? opacity : c.alpha)) / (c.hidden ? 3 : 1);
            if (!c.ways()) {
                disc(canvas, c.x, c.y, c.r, (held & c.bits) != 0 || c == chosen, a, labels[Integer.numberOfTrailingZeros(c.bits)]);
                continue;
            }
            final boolean now = steering != NOBODY;
            final float x = now ? steerX : c.x, y = now ? steerY : c.y, r = radius(0) / ((x(3) - x(2)) / 2 + radius(0)) * c.r, way = c.r - r;
            for (int i = 0; i < WAYS; i++) disc(canvas, x + (i == 2 ? -way : i == 3 ? way : 0), y + (i == 0 ? -way : i == 1 ? way : 0), r, (held >> i & 1) != 0 || c == chosen, a, labels[i]);
        }
        if (flexible && steering != NOBODY) {
            final int a = (int) (255 * opacity);
            final float r = steerSize();
            disc(canvas, steerX, steerY, r, false, a, null);
            disc(canvas, steerX + pushX * r * 0.6f, steerY + pushY * r * 0.6f, r * 0.42f, true, a, null);
        }
        if (editing) drawEditor(canvas);
    }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        if (editing) return edit(e);
        if (optionsOpen.getAsBoolean()) return true;  // fingers that still rest here
        final int action = e.getActionMasked(), finger = e.getPointerId(e.getActionIndex());
        final boolean started = action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN;
        final boolean ended = action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_POINTER_UP;
        if (action == MotionEvent.ACTION_CANCEL) {
            release();
            return true;
        }
        final boolean byMouse = KeyMap.ofMouse(e);
        if (started && byMouse) mouse.run();
        if (started) use(!byMouse);
        if (action == MotionEvent.ACTION_POINTER_DOWN && onMenu == NOBODY && overMenu(e.getX(e.getActionIndex()), e.getY(e.getActionIndex()))) {
            onMenu = finger;
            menu.setPressed(true);
        } else if (started && (byMouse || at(e.getX(e.getActionIndex()), e.getY(e.getActionIndex())) == 0)) {
            if (!byMouse && steers(e.getX(e.getActionIndex()), e.getY(e.getActionIndex()))) steering = finger;
            else if (pointing == NOBODY) pointing = finger;
        }
        int now = 0;
        boolean opens = false;
        for (int i = 0; i < e.getPointerCount(); i++) {
            final boolean gone = ended && i == e.getActionIndex();
            if (e.getPointerId(i) == onMenu) {
                if (!gone) continue;
                opens = overMenu(e.getX(i), e.getY(i));
                leaveMenu();
            } else if (e.getPointerId(i) == pointing) {
                Native.setPointer(!gone, e.getX(i) / getWidth(), e.getY(i) / getHeight());
                if (gone) pointing = NOBODY;
            } else if (e.getPointerId(i) == steering) {
                if (gone) letGo();
                else steer(e.getX(i), e.getY(i));
            } else if (!gone && !byMouse) {
                now |= at(e.getX(i), e.getY(i));
            }
        }
        hold(now | steered);
        if (opens) menu.performClick();
        return true;
    }

    private boolean overMenu(float x, float y) { return menu.getVisibility() == VISIBLE && x >= menu.getLeft() && x < menu.getRight() && y >= menu.getTop() && y < menu.getBottom(); }

    private void leaveMenu() {
        onMenu = NOBODY;
        menu.setPressed(false);
    }

    void release() {
        if (pointing != NOBODY) Native.setPointer(false, 0, 0);
        pointing = NOBODY;
        if (onMenu != NOBODY) leaveMenu();
        letGo();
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

    // ---- the editor: "place and look of each" as "name=x,y,size,hidden,opacity;..."

    private static final float LEAST_OPACITY = 0.05f, LEAST = 0.4f, MOST = 3;
    private static final int SMALLER = 0, LARGER = 1, HIDE = 2, SEE_THROUGH = 3, RESET = 4, DONE = 5;
    private static final int[] TOOLS = {R.string.edit_size_minus, R.string.edit_size_plus, R.string.edit_hide, R.string.edit_opacity, R.string.edit_reset, R.string.edit_done};

    interface Edited { void done(String layout, float opacity); }

    private boolean editing, sliderOpen;
    private Edited edited;
    private Control chosen;
    private int dragging = NOBODY, pinching = NOBODY, sliding = NOBODY;
    private float dragX, dragY, pinchFrom, pinchSize;
    private final RectF[] tools = new RectF[TOOLS.length];
    private final RectF slider = new RectF();

    private static float between(float v, float least, float most) { return Math.max(least, Math.min(most, v)); }

    private String written() {
        final StringBuilder b = new StringBuilder();
        for (Control c : controls)
            if (!c.isUsual()) b.append(c.key).append('=').append(c.px).append(',').append(c.py).append(',').append(c.size).append(',').append(c.hidden ? 1 : 0).append(',').append(c.alpha).append(';');
        return b.toString();
    }

    private void read(String all) {
        for (Control c : controls) {
            c.usual();
            for (String part : all.split(";")) {
                final int eq = part.indexOf('=');
                final String[] v = part.substring(eq + 1).split(",");
                if (eq < 0 || v.length != 5 || !c.key.equals(part.substring(0, eq))) continue;
                try {
                    final float x = Float.parseFloat(v[0]), y = Float.parseFloat(v[1]), size = Float.parseFloat(v[2]), alpha = Float.parseFloat(v[4]);
                    if (!Float.isNaN(x) && !Float.isNaN(y)) {
                        c.px = between(x, 0, 1);
                        c.py = between(y, 0, 1);
                    }
                    if (!Float.isNaN(size)) c.size = between(size, LEAST, MOST);
                    c.hidden = v[3].equals("1");
                    if (!Float.isNaN(alpha)) c.alpha = between(alpha, LEAST_OPACITY, 1);
                } catch (NumberFormatException ignored) {
                }
            }
        }
    }

    boolean editing() { return editing; }

    void edit(Edited then) {
        release();
        edited = then;
        setEditing(true);
    }

    private void setEditing(boolean on) {
        editing = on;
        sliderOpen = false;
        chosen = null;
        dragging = pinching = sliding = NOBODY;
        menu.setClickable(!on);  // a finger on it may be for a button under it
        menu.setVisibility(on || shown ? VISIBLE : GONE);
        layOut();
    }

    void endEdit() {
        if (!editing) return;
        final String layout = written();
        setEditing(false);
        edited.done(layout, opacity);
    }

    private void tool(int i) {
        switch (i) {
            case SMALLER:
            case LARGER:
                if (chosen != null) chosen.size = between(chosen.size * (i == SMALLER ? 0.9f : 1.1f), LEAST, MOST);
                break;
            case HIDE:
                if (chosen != null) chosen.hidden = !chosen.hidden;
                break;
            case SEE_THROUGH:
                sliderOpen = !sliderOpen;
                sliding = NOBODY;
                break;
            case RESET:
                for (Control c : controls) c.usual();
                opacity = OPACITY;
                chosen = null;
                break;
            default:
                endEdit();
                return;
        }
        layOut();
    }

    private float shownOpacity() { return chosen != null && !Float.isNaN(chosen.alpha) ? chosen.alpha : opacity; }

    private void slideTo(float x) {
        final float to = Math.round((LEAST_OPACITY + between((x - slider.left) / slider.width(), 0, 1) * (1 - LEAST_OPACITY)) * 100) / 100f;
        if (chosen == null) opacity = to;
        else chosen.alpha = Math.abs(to - opacity) < 0.005f ? Float.NaN : to;
        invalidate();
    }

    private Control find(float x, float y) {
        for (float reach : new float[] {1, REACH_TO_FIND})
            for (Control c : controls) if (usable(c) && c.at(x, y, reach)) return c;
        return null;
    }

    private void editDown(int finger, float x, float y, MotionEvent e) {
        for (int i = 0; i < tools.length; i++)
            if (tools[i] != null && tools[i].contains(x, y)) {
                tool(i);
                return;
            }
        final float beside = 24 * getResources().getDisplayMetrics().density;
        if (sliderOpen && sliding == NOBODY && x > slider.left - beside && x < slider.right + beside && y > slider.top && y < slider.bottom) {
            sliding = finger;
            slideTo(x);
            return;
        }
        final int first = dragging == NOBODY ? -1 : e.findPointerIndex(dragging);
        if (first >= 0 && chosen != null) {
            if (pinching != NOBODY) return;
            pinching = finger;
            pinchFrom = Math.max(1, (float) Math.hypot(x - e.getX(first), y - e.getY(first)));
            pinchSize = chosen.size;
            return;
        }
        chosen = find(x, y);
        if (chosen != null) {
            dragging = finger;
            dragX = chosen.x - x;
            dragY = chosen.y - y;
        }
        invalidate();
    }

    private boolean edit(MotionEvent e) {
        final int action = e.getActionMasked(), at = e.getActionIndex(), finger = e.getPointerId(at);
        if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN) {
            editDown(finger, e.getX(at), e.getY(at), e);
        } else if (action == MotionEvent.ACTION_MOVE) {
            final int slide = sliding == NOBODY ? -1 : e.findPointerIndex(sliding), drag = dragging == NOBODY ? -1 : e.findPointerIndex(dragging), pinch = pinching == NOBODY ? -1 : e.findPointerIndex(pinching);
            if (slide >= 0) slideTo(e.getX(slide));
            if (chosen == null || drag < 0) return true;
            if (pinch >= 0) {
                chosen.size = between(pinchSize * (float) Math.hypot(e.getX(pinch) - e.getX(drag), e.getY(pinch) - e.getY(drag)) / pinchFrom, LEAST, MOST);
            } else {
                chosen.px = between((e.getX(drag) + dragX) / getWidth(), 0, 1);
                chosen.py = between((e.getY(drag) + dragY) / getHeight(), 0, 1);
            }
            layOut();
        } else if (action == MotionEvent.ACTION_CANCEL) {
            dragging = pinching = sliding = NOBODY;
        } else {
            if (finger == sliding) sliding = NOBODY;
            if (finger == dragging) dragging = pinching = NOBODY;
            else if (finger == pinching) pinching = NOBODY;
        }
        return true;
    }

    private String toolLabel(int i) {
        if (i == HIDE) return getContext().getString(chosen != null && chosen.hidden ? R.string.edit_show : R.string.edit_hide);
        if (i == SEE_THROUGH) return getContext().getString(R.string.edit_opacity, Math.round(shownOpacity() * 100));
        return getContext().getString(TOOLS[i]);
    }

    private void drawEditor(Canvas canvas) {
        final float d = getResources().getDisplayMetrics().density, h = 40 * d, gap = 8 * d, pad = 14 * d;
        final Paint t = new Paint(Paint.ANTI_ALIAS_FLAG), box = new Paint(Paint.ANTI_ALIAS_FLAG);
        t.setTextSize(15 * d);
        t.setFakeBoldText(true);
        t.setTextAlign(Paint.Align.CENTER);
        final float frame = TOOLS.length * (2 * pad + gap) - gap;
        float words = 0;
        for (int i = 0; i < TOOLS.length; i++) words += t.measureText(toolLabel(i));
        if (words + frame > getWidth() - 2 * gap) {
            final float k = Math.max(0.5f, (getWidth() - 2 * gap - frame) / words);
            t.setTextSize(t.getTextSize() * k);
            words *= k;
        }
        float x = (getWidth() - words - frame) / 2, y = 10 * d;
        for (int i = 0; i < TOOLS.length; i++) {
            final float w = t.measureText(toolLabel(i)) + 2 * pad;
            tools[i] = new RectF(x, y, x + w, y + h);
            box.setColor(i == DONE ? 0xE02E7D32 : 0xE0202020);
            canvas.drawRoundRect(tools[i], h / 2, h / 2, box);
            t.setColor(i <= HIDE && chosen == null ? 0xFF808080 : 0xFFFFFFFF);
            canvas.drawText(toolLabel(i), x + w / 2, y + h / 2 - (t.descent() + t.ascent()) / 2, t);
            x += w + gap;
        }
        y += h;
        if (sliderOpen) {
            drawSlider(canvas, y + 8 * d, d);
            y += 52 * d;
        }
        t.setTextSize(13 * d);
        t.setColor(0xFFFFFFFF);
        t.setShadowLayer(3 * d, 0, 0, 0xFF000000);
        final float middle = getWidth() / 2f;
        canvas.drawText(getContext().getString(R.string.edit_help), middle, y + 22 * d, t);
        canvas.drawText(getContext().getString(flexible ? R.string.edit_layout_flexible : R.string.edit_layout_classic), middle, y + 42 * d, t);
        if (sliderOpen) canvas.drawText(getContext().getString(chosen != null ? R.string.edit_opacity_one : R.string.edit_opacity_all), middle, y + 62 * d, t);
    }

    private void drawSlider(Canvas canvas, float top, float d) {
        final float w = Math.min(getWidth() - 32 * d, 420 * d), h = 44 * d, x = (getWidth() - w) / 2, y = top + h / 2;
        final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        p.setColor(0xE0202020);
        canvas.drawRoundRect(x, top, x + w, top + h, h / 2, h / 2, p);
        slider.set(x + h / 2, top, x + w - h / 2, top + h);
        final float at = slider.left + (shownOpacity() - LEAST_OPACITY) / (1 - LEAST_OPACITY) * slider.width();
        p.setStrokeWidth(6 * d);
        p.setStrokeCap(Paint.Cap.ROUND);
        p.setColor(0x50FFFFFF);
        canvas.drawLine(slider.left, y, slider.right, y, p);
        p.setColor(0xFFFFC107);
        canvas.drawLine(slider.left, y, at, y, p);
        p.setColor(0xFFFFFFFF);
        canvas.drawCircle(at, y, 12 * d, p);
    }
}
