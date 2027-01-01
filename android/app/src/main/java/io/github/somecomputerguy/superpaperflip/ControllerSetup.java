package io.github.somecomputerguy.superpaperflip;

import android.graphics.Canvas;
import android.graphics.ColorFilter;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PixelFormat;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.drawable.Drawable;
import android.os.SystemClock;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.util.HashMap;
import java.util.HashSet;
import java.util.Map;
import java.util.Set;

/** The guide for one controller: whether its letters or the places of its buttons count, then a picture of it to try every button. */
final class ControllerSetup {
    private static final Set<String> offered = new HashSet<>();  // each once while the app runs

    private final MainActivity a;
    private final InputDevice dev;
    private final Runnable done;  // after the last step or a cancel
    private boolean advancing;    // a step closes for the next one, not a cancel

    private ControllerSetup(MainActivity a, InputDevice dev, Runnable done) {
        this.a = a;
        this.dev = dev;
        this.done = done;
        a.holdForDialog(true);
    }

    private static boolean chosen(MainActivity a, InputDevice d) { return a.prefs.contains(InputMapper.SETTING + "@" + d.getDescriptor()); }

    private static boolean has(InputDevice d, int... codes) {
        for (boolean one : d.hasKeys(codes)) if (one) return true;
        return false;
    }

    /** Nobody has been asked about it, it has no buttons that the player chose, and the picture shows some of its buttons: simple ones only have numbers. */
    static boolean isNew(MainActivity a, InputDevice d) {
        return has(d, PadPicture.CODES) && !offered.contains(d.getDescriptor()) && !a.prefs.getBoolean("pad_asked@" + d.getDescriptor(), false) && !chosen(a, d);
    }

    /** "Set it up?" for a controller used for the first time (Later: asked again when the app next starts) */
    static void offer(MainActivity a, InputDevice dev, Runnable done) {
        offered.add(dev.getDescriptor());
        final ControllerSetup s = new ControllerSetup(a, dev, done);
        s.step(new GameDialog(a).title(R.string.cs_offer_title).message(a.getString(R.string.cs_offer_text, dev.getName()))
                .button(R.string.cs_offer_never, s::asked)
                .button(R.string.cs_offer_later, null)
                .button(R.string.cs_offer_yes, s.then(() -> {
                    s.asked();
                    s.layout();
                })));
    }

    static void start(MainActivity a, InputDevice dev, Runnable done) {
        final ControllerSetup s = new ControllerSetup(a, dev, done);
        s.asked();
        s.layout();
    }

    private void asked() { a.prefs.edit().putBoolean("pad_asked@" + dev.getDescriptor(), true).apply(); }

    private void end() {
        a.holdForDialog(false);
        done.run();
    }

    /** shows a step; closing it any other way than then() ends the setup */
    private void step(GameDialog d) {
        d.setOnDismissListener(x -> {
            if (advancing) advancing = false;
            else end();
        });
        d.show();
    }

    // a dialog's buttons close it before they run
    private Runnable then(Runnable step) {
        return () -> {
            advancing = true;
            step.run();
        };
    }

    private InputMapper mapper() { return new InputMapper(a.prefs, dev); }

    private boolean lettersDiffer() {
        final InputMapper m = mapper();
        return !m.sony() && !java.util.Arrays.equals(m.byPlace(), m.map.usual);
    }

    private void layout() {
        if (!lettersDiffer()) {
            tryIt();
            return;
        }
        final InputMapper m = mapper();
        final boolean letters = m.map.code[InputMapper.JUMP] == m.map.usual[InputMapper.JUMP];
        final GameDialog d = new GameDialog(a).title(R.string.cs_title).message(dev.getName() + "\n\n" + a.getString(R.string.cs_face_text));
        d.button(R.string.cs_face_letters, then(() -> choose(true)));
        if (letters) d.primary();
        d.button(R.string.cs_face_position, then(() -> choose(false)));
        step(d);
    }

    private void choose(boolean letters) {
        final InputMapper m = mapper();
        m.map.setFaces(letters ? m.map.usual : m.byPlace());
        m.save(a.prefs);
        a.pads().changed();
        tryIt();
    }

    private void tryIt() {
        final InputMapper m = mapper();
        final boolean change = lettersDiffer();
        final boolean byStart = has(dev, KeyEvent.KEYCODE_BUTTON_START), bySelect = change && has(dev, KeyEvent.KEYCODE_BUTTON_SELECT, KeyEvent.KEYCODE_BACK) && !m.shortMark(KeyEvent.KEYCODE_BUTTON_SELECT).isEmpty();
        final String start = m.name(a, KeyEvent.KEYCODE_BUTTON_START), select = m.name(a, KeyEvent.KEYCODE_BUTTON_SELECT);
        final LinearLayout box = new LinearLayout(a);
        box.setOrientation(LinearLayout.VERTICAL);
        final PadPicture picture = new PadPicture(a, m);
        box.addView(picture, new LinearLayout.LayoutParams(-1, Math.min(px(300), (int) (a.getResources().getDisplayMetrics().heightPixels * 0.35f))));
        final Map<Integer, TextView> rows = new HashMap<>();
        final String[] names = InputMapper.names(a);
        for (int code : PadPicture.CODES) {
            if (m.shortMark(code).isEmpty()) continue;
            final int f = m.function(code);
            final TextView r = new TextView(a);
            r.setText(m.name(a, code) + "  \u2192  " + (f < 0 ? a.getString(R.string.cs_nothing) : names[f]));
            r.setTextColor(GameUi.INK);
            r.setTextSize(15);
            r.setPadding(px(10), px(3), px(10), px(3));
            box.addView(r);
            rows.put(code, r);
        }
        final GameDialog d = new GameDialog(a).title(R.string.cs_try_title).content(box)
                .message(!byStart ? a.getString(R.string.cs_try_hold) : bySelect ? a.getString(R.string.cs_try_text, start, select) : a.getString(R.string.cs_try_only, start));
        if (change) d.button(R.string.cs_change, then(this::layout));
        d.button(R.string.cs_done, null);
        final Hold hold = byStart ? null : new Hold(d, change ? 1 : 0);
        d.watchKeys(dev, (code, down) -> {
            if (hold != null) hold.key(code, down);
            // taken when it is let go, so that the game or the menu does not hear it
            if (!down && picture.held.contains(code)) {
                if (code == KeyEvent.KEYCODE_BUTTON_START) d.press(change ? 1 : 0);
                else if (change && code == KeyEvent.KEYCODE_BUTTON_SELECT) d.press(0);
            }
            if (down) picture.held.add(code);
            else picture.held.remove(code);
            picture.invalidate();
            final TextView r = rows.get(code);
            if (r == null) return;
            r.setBackground(down ? GameUi.slot(a, GameUi.GLOW, GameUi.YELLOW) : null);
            if (down) r.requestRectangleOnScreen(new Rect(0, 0, r.getWidth(), r.getHeight()));
        });
        step(d);
    }

    /** Any button that is held presses one of the dialog's, which fills up meanwhile. */
    private static final class Hold extends Drawable implements Runnable {
        private static final long TIME = 1200, REST = 150;
        private final GameDialog dialog;
        private final int index;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path pill = new Path();
        private View button;
        private int code;
        private long since;

        Hold(GameDialog dialog, int index) {
            this.dialog = dialog;
            this.index = index;
            paint.setColor(0x66FFFFFF);
        }

        void key(int key, boolean down) {
            if (!down && key != code) return;
            stop();
            if (!down) return;
            code = key;
            since = SystemClock.uptimeMillis();
            button = dialog.buttonView(index);
            button.setForeground(this);
            button.postOnAnimation(this);
        }

        private void stop() {
            if (button == null) return;
            button.removeCallbacks(this);
            button.setForeground(null);
            button = null;
        }

        private long held() { return SystemClock.uptimeMillis() - since; }

        @Override
        public void run() {
            if (button == null || !dialog.isShowing()) return;
            if (held() >= TIME) {
                stop();
                dialog.press(index);
                return;
            }
            invalidateSelf();
            button.postOnAnimation(this);
        }

        @Override
        public void draw(Canvas c) {
            final long t = held();
            if (t < REST) return;
            final Rect b = getBounds();
            pill.rewind();
            pill.addRoundRect(new RectF(b), b.height() / 2f, b.height() / 2f, Path.Direction.CW);
            c.save();
            c.clipPath(pill);
            c.drawRect(b.left, b.top, b.left + b.width() * Math.min(1f, (float) t / TIME), b.bottom, paint);
            c.restore();
        }

        @Override public void setAlpha(int alpha) {}
        @Override public void setColorFilter(ColorFilter f) {}
        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }

    private int px(float v) { return GameUi.px(a, v); }
}
