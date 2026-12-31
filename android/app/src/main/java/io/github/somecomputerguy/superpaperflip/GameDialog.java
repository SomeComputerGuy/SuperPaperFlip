package io.github.somecomputerguy.superpaperflip;

import android.app.Dialog;
import android.content.Context;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.ColorDrawable;
import android.os.Bundle;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.List;

/**
 * A dialog: the box of the start pages over the dimmed screen (or in the place of theirs), the title on a plate,
 * a message that scrolls when long, ON/OFF rows and buttons. A controller's lower button presses the selected button,
 * the right one cancels, the right stick scrolls. On a TV or with a controller something is selected from the start.
 */
final class GameDialog extends Dialog {
    interface Toggle { void set(boolean on); }

    private CharSequence title, message;
    private View content;
    private final List<Object[]> toggles = new ArrayList<>();   // {label, boolean[] state, Toggle}
    private final List<Object[]> buttons = new ArrayList<>();   // {label, Runnable}, left to right
    private boolean cancelable = true;
    private android.graphics.Rect within;

    GameDialog(Context c) { super(c, android.R.style.Theme_Translucent_NoTitleBar_Fullscreen); }

    @Override
    protected void onStart() {
        super.onStart();
        MainActivity.dialogShown(this);
    }

    @Override
    protected void onStop() {
        MainActivity.dialogGone(this);
        super.onStop();
    }

    GameDialog title(int res) { title = getContext().getString(res); return this; }
    GameDialog title(CharSequence t) { title = t; return this; }
    GameDialog message(int res) { message = getContext().getString(res); return this; }
    GameDialog message(CharSequence m) { message = m; return this; }

    private TextView messageView;

    /** a shown dialog's message changed (main thread): a progress line */
    void setMessage(CharSequence m) {
        message = m;
        if (messageView != null) messageView.setText(m);
    }
    GameDialog content(View v) { content = v; return this; }

    /** An ON/OFF row; `set` gets each change. */
    GameDialog toggle(CharSequence label, boolean on, Toggle set) {
        toggles.add(new Object[] {label, new boolean[] {on}, set});
        return this;
    }

    /** A button (they appear in the order added, the last one on the right); `run` may be null. */
    GameDialog button(int label, Runnable run) { return button(label, run, true); }

    /** The same, greyed out and without effect when `enabled` is false. */
    GameDialog button(int label, Runnable run, boolean enabled) {
        if (label == R.string.opt_cancel || label == android.R.string.cancel) cancels.add(buttons.size());
        buttons.add(new Object[] {getContext().getString(label), run, enabled});
        return this;
    }

    /** a button with a text of its own (not a resource) */
    GameDialog button(CharSequence label, Runnable run) {
        buttons.add(new Object[] {label.toString(), run, true});
        return this;
    }

    private int primary = -1;

    GameDialog primary() { primary = buttons.size() - 1; return this; }

    private final java.util.Set<Integer> red = new java.util.HashSet<>();
    private final java.util.Set<Integer> cancels = new java.util.HashSet<>();

    GameDialog destructive() { red.add(buttons.size() - 1); return this; }

    private int primaryIndex() { return primary >= 0 ? primary : buttons.size() - 1; }

    GameDialog cancelable(boolean c) { cancelable = c; return this; }

    private java.util.function.BooleanSupplier back;

    GameDialog back(java.util.function.BooleanSupplier b) { back = b; return this; }

    @Override
    public void cancel() {
        if (back == null || !back.getAsBoolean()) super.cancel();
    }

    void toTop() { if (scroll != null) scroll.scrollTo(0, 0); }

    void enable(int index, boolean on) {
        View v = buttonViews.get(index);
        v.setEnabled(on);
        v.setFocusable(on);
        v.setAlpha(on ? 1 : 0.4f);
    }

    boolean selects() { return MainActivity.isTv(getContext()) || Pads.connected(); }

    private boolean wordsOnly;

    private boolean scrollWords(KeyEvent e) {
        int code = e.getKeyCode(), dir = code == KeyEvent.KEYCODE_DPAD_UP ? -1 : code == KeyEvent.KEYCODE_DPAD_DOWN ? 1 : 0;
        if (dir == 0 || !wordsOnly || scroll == null || !scroll.canScrollVertically(dir) || e.getAction() != KeyEvent.ACTION_DOWN) return false;
        scroll.smoothScrollBy(0, dir * scroll.getHeight() / 3);
        return true;
    }

    private boolean centred;

    GameDialog centred() { centred = true; return this; }

    private boolean needsToggle;

    /** The last button works only while one of the rows is on. */
    GameDialog needsToggle() { needsToggle = true; return this; }

    private void toggled() {
        if (needsToggle) enable(buttonViews.size() - 1, toggles.stream().anyMatch(t -> ((boolean[]) t[1])[0]));
    }

    private Runnable info;

    GameDialog info(Runnable tap) { info = tap; return this; }

    interface Capture { void got(int keyCode, android.view.InputDevice from); }
    private Capture capture;
    private int captureCode;  // the controller button pressed, taken when it is released
    private android.view.InputDevice captureFrom;

    /**
     * Waits for a controller button (InputMapper.assignable; triggers and a hat count as their buttons) and passes it on
     * once released, so its release doesn't reach anything else; Home / Guide cancels. While waiting, the controller
     * doesn't operate the dialog.
     */
    GameDialog captureButton(Capture c) { capture = c; return this; }

    interface KeyWatch { void key(int code, boolean down); }
    private KeyWatch watch;
    private android.view.InputDevice watched;
    private final java.util.Set<Integer> watchedAxes = new java.util.HashSet<>();

    /** Every button of `d` goes to `w`, triggers and a hat as their buttons, instead of operating the dialog. */
    GameDialog watchKeys(android.view.InputDevice d, KeyWatch w) {
        watched = d;
        watch = w;
        return this;
    }

    private boolean ofKeys;  // the capture is for a key or a mouse button; Esc and Back cancel

    GameDialog captureKey(Capture c) {
        ofKeys = true;
        return captureButton(c);
    }

    private boolean capturesKey(KeyEvent e) {
        if (e.getKeyCode() == KeyEvent.KEYCODE_BACK && e.isFromSource(android.view.InputDevice.SOURCE_MOUSE)) return true;
        if (!KeyMap.assignable(e)) return false;
        if (e.getAction() == KeyEvent.ACTION_DOWN && e.getRepeatCount() == 0 && captureCode == 0) captureCode = e.getKeyCode();
        else if (e.getAction() == KeyEvent.ACTION_UP && e.getKeyCode() == captureCode) captured();
        return true;
    }

    private boolean capturesMouse(android.view.MotionEvent e) {
        int button = KeyMap.mouseButton(e), wheel = KeyMap.wheel(e);
        if (wheel != 0 && captureCode == 0) {
            captureCode = wheel;
            captured();
            return true;
        }
        if (button == 0) return false;
        if (e.getActionMasked() == android.view.MotionEvent.ACTION_BUTTON_PRESS && captureCode == 0) captureCode = button;
        else if (e.getActionMasked() == android.view.MotionEvent.ACTION_BUTTON_RELEASE && button == captureCode) captured();
        return true;
    }

    @Override
    public boolean dispatchTouchEvent(android.view.MotionEvent e) {
        boolean other = capture != null && ofKeys && e.isFromSource(android.view.InputDevice.SOURCE_MOUSE) && (captureCode > KeyMap.MOUSE || (e.getButtonState() & ~android.view.MotionEvent.BUTTON_PRIMARY) != 0);
        return other || super.dispatchTouchEvent(e);
    }

    /** switched off and on, it has another number */
    private boolean ofWatched(android.view.InputEvent e) { return e.getDevice() != null && e.getDevice().getDescriptor().equals(watched.getDescriptor()); }

    private boolean ofCapture(android.view.InputEvent e) { return captureFrom == null || captureFrom.getId() == e.getDeviceId(); }

    private void captured() {
        Capture c = capture;
        dismiss();
        c.got(captureCode, captureFrom);
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent e) {
        if (MainActivity.instance != null) MainActivity.instance.pads().optionsPressed(e);
        int code = e.getKeyCode();
        if (watch != null && Pads.isPad(e.getDevice())) {
            if (code == KeyEvent.KEYCODE_BACK) code = KeyEvent.KEYCODE_BUTTON_SELECT;
            if (ofWatched(e) && code != KeyEvent.KEYCODE_BUTTON_MODE && e.getRepeatCount() == 0) watch.key(code, e.getAction() == KeyEvent.ACTION_DOWN);
            return true;
        }
        if (capture != null && ofKeys) return capturesKey(e) || super.dispatchKeyEvent(e);
        if (capture == null || !(Pads.isPad(e.getDevice()) || KeyEvent.isGamepadButton(code))) return scrollWords(e) || super.dispatchKeyEvent(e);
        if (code == KeyEvent.KEYCODE_BACK) code = KeyEvent.KEYCODE_BUTTON_SELECT;
        if (code == KeyEvent.KEYCODE_BUTTON_MODE) {
            if (e.getAction() == KeyEvent.ACTION_UP) dismiss();
            return true;
        }
        if (!InputMapper.assignable(code)) return true;
        if (e.getAction() == KeyEvent.ACTION_DOWN && captureCode == 0 && e.getRepeatCount() == 0) {
            captureCode = code;
            captureFrom = e.getDevice();
        } else if (e.getAction() == KeyEvent.ACTION_UP && code == captureCode && ofCapture(e)) captured();
        return true;
    }

    @Override
    public boolean dispatchGenericMotionEvent(android.view.MotionEvent e) {
        if (capture != null && ofKeys) return capturesMouse(e) || super.dispatchGenericMotionEvent(e);
        if (!Pads.isPad(e.getDevice())) return super.dispatchGenericMotionEvent(e);
        if (MainActivity.instance != null) MainActivity.instance.pads().movedInMenu(e);
        if (watch != null) {
            if (!ofWatched(e)) return true;
            List<Integer> now = InputMapper.analogButtons(e);
            for (int c : new ArrayList<>(watchedAxes)) if (!now.contains(c) && watchedAxes.remove(c)) watch.key(c, false);
            for (int c : now) if (watchedAxes.add(c)) watch.key(c, true);
            return true;
        }
        if (capture == null) {
            if (e.getAction() == android.view.MotionEvent.ACTION_MOVE) rightStick(e);
            return super.dispatchGenericMotionEvent(e);
        }
        List<Integer> held = InputMapper.analogButtons(e);
        if (captureCode == 0 && !held.isEmpty()) {
            captureCode = held.get(0);
            captureFrom = e.getDevice();
        } else if (captureCode != 0 && !held.contains(captureCode) && isAnalog(captureCode) && ofCapture(e)) captured();
        return true;
    }

    private static boolean isAnalog(int code) {
        return code == KeyEvent.KEYCODE_BUTTON_L2 || code == KeyEvent.KEYCODE_BUTTON_R2 || code == KeyEvent.KEYCODE_DPAD_UP
                || code == KeyEvent.KEYCODE_DPAD_DOWN || code == KeyEvent.KEYCODE_DPAD_LEFT || code == KeyEvent.KEYCODE_DPAD_RIGHT;
    }

    // the right stick scrolls the message (each frame while held, faster the further it is pushed)
    private ScrollView scroll;
    private float stickY;
    private boolean stickRunning;

    private void rightStick(android.view.MotionEvent e) {
        android.view.InputDevice dev = e.getDevice();
        boolean zrz = dev.getMotionRange(android.view.MotionEvent.AXIS_Z) != null
                && dev.getMotionRange(android.view.MotionEvent.AXIS_RZ) != null;
        int ax = zrz ? android.view.MotionEvent.AXIS_RZ : android.view.MotionEvent.AXIS_RY;
        android.view.InputDevice.MotionRange r = dev.getMotionRange(ax, e.getSource());
        float v = r == null ? 0 : e.getAxisValue(ax);
        float flat = r == null ? 0 : Math.max(r.getFlat(), 0.2f);
        stickY = Math.abs(v) < flat ? 0 : (v - Math.signum(v) * flat) / (1f - flat);
        if (stickY != 0 && !stickRunning && scroll != null) {
            stickRunning = true;
            android.view.Choreographer.getInstance().postFrameCallback(stickFrame);
        }
    }

    private final android.view.Choreographer.FrameCallback stickFrame = new android.view.Choreographer.FrameCallback() {
        @Override
        public void doFrame(long t) {
            if (stickY == 0 || scroll == null || !isShowing()) { stickRunning = false; return; }
            float s = Math.signum(stickY) * stickY * stickY;  // (fine control near the centre)
            scroll.scrollBy(0, Math.round(s * px(22)));
            android.view.Choreographer.getInstance().postFrameCallback(this);
        }
    };

    /** With a controller, the first row of the content / toggles, else the last enabled button (the green one). */
    private void preselect(View body, List<View> rows) {
        if (watch != null || !selects()) return;
        View target = null;
        ArrayList<View> f = body.getFocusables(View.FOCUS_DOWN);
        if (!f.isEmpty()) target = f.get(0);
        else if (!rows.isEmpty()) target = rows.get(0);
        else if (red.contains(primaryIndex())) {
            for (int i = 0; i < buttonViews.size() && target == null; i++)
                if (!red.contains(i) && buttonViews.get(i).isEnabled()) target = buttonViews.get(i);
        }
        else if (primaryIndex() >= 0 && primaryIndex() < buttonViews.size() && buttonViews.get(primaryIndex()).isEnabled()) target = buttonViews.get(primaryIndex());
        else for (int i = buttonViews.size() - 1; i >= 0 && target == null; i--)
            if (buttonViews.get(i).isEnabled()) target = buttonViews.get(i);
        if (target == null) return;
        View t = target;
        t.post(() -> {
            t.requestFocusFromTouch();  // (leaves touch mode, so it shows selected and the right button presses it)
            if (scroll != null && isInside(t, scroll)) {
                // the message's start stays in view when the row fits on the first screenful as well
                android.graphics.Rect r = new android.graphics.Rect();
                t.getDrawingRect(r);
                scroll.offsetDescendantRectToMyCoords(t, r);
                if (r.bottom + scroll.getScrollY() <= scroll.getHeight()) scroll.scrollTo(0, 0);
            }
        });
    }

    private static boolean isInside(View v, View ancestor) {
        for (android.view.ViewParent p = v.getParent(); p != null; p = p.getParent()) if (p == ancestor) return true;
        return false;
    }

    GameDialog within(android.graphics.Rect r) { within = r; return this; }

    /** Presses the button at `index` (in the order added), as a tap would. */
    void press(int index) {
        if (index < buttonViews.size()) buttonViews.get(index).performClick();
    }

    private final List<View> buttonViews = new ArrayList<>();

    /** the button at `index` (in the order added) once shown, else null */
    View buttonView(int index) { return index < buttonViews.size() ? buttonViews.get(index) : null; }

    private int px(float v) { return GameUi.px(getContext(), v); }

    private void sound(int which) {
        Context c = getContext();
        while (c instanceof android.content.ContextWrapper && !(c instanceof MainActivity)) c = ((android.content.ContextWrapper) c).getBaseContext();
        if (c instanceof MainActivity) MenuSounds.play((MainActivity) c, which);
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        setCancelable(cancelable);
        setCanceledOnTouchOutside(false);
        Window w = getWindow();
        w.setBackgroundDrawable(new ColorDrawable(0x99203448));
        w.setLayout(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT);
        root = build();
        Lettering.on(root);
        if (within == null) {
            PageMotion.Mark mark = new PageMotion.Mark(getContext());
            root.addView(mark, new FrameLayout.LayoutParams(-1, -1));
            root.addView(new PageMotion.Pacer(getContext()) {
                @Override void move() { mark.move(); }
            }, new FrameLayout.LayoutParams(0, 0));
        }
        setContentView(root);
        preselect(body, rows);
        WindowInsetsController ic = w.getInsetsController();
        if (ic != null) {
            ic.hide(WindowInsets.Type.systemBars());
            ic.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
        }
    }

    private FrameLayout root;
    private LinearLayout body;
    private final List<View> rows = new ArrayList<>();

    private FrameLayout build() {
        if (content != null && content.getParent() != null) ((ViewGroup) content.getParent()).removeView(content);
        buttonViews.clear();
        rows.clear();
        Context c = getContext();
        boolean bare = message == null && content == null && toggles.isEmpty();
        FrameLayout root = new FrameLayout(c);
        root.addView(Fingers.rest(c), new FrameLayout.LayoutParams(-1, -1));
        int screenW = c.getResources().getDisplayMetrics().widthPixels, screenH = c.getResources().getDisplayMetrics().heightPixels;
        int maxW = Math.min(screenW - px(64), px(760));
        LinearLayout card = new LinearLayout(c);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setBackground(GameUi.Plate.box(c));
        android.graphics.Rect pad = new android.graphics.Rect();
        card.getBackground().getPadding(pad);
        int extra = within != null ? 0 : px(12);
        card.setPadding(pad.left + px(6) + extra, pad.top + px(2) + extra, pad.right + px(6) + extra, pad.bottom + px(4) + extra);
        FrameLayout.LayoutParams clp = new FrameLayout.LayoutParams(-2, -2, Gravity.CENTER);
        clp.topMargin = px(8);
        clp.bottomMargin = px(8);  // (the card fits the screen: the scrolling part shrinks, the buttons stay in view)
        if (within != null) {
            FrameLayout slot = new FrameLayout(c);
            slot.addView(card, new FrameLayout.LayoutParams(-1, -2, Gravity.CENTER));
            FrameLayout.LayoutParams slp = new FrameLayout.LayoutParams(within.width(), within.height(), Gravity.LEFT | Gravity.TOP);
            root.addOnLayoutChangeListener((v, l, t, r, b, ol, ot, or, ob) -> {
                int[] at = new int[2];
                v.getLocationOnScreen(at);
                int left = within.left - at[0], top = within.top - at[1], height = Math.min(within.height(), b - t - top);
                if (slp.leftMargin == left && slp.topMargin == top && slp.height == height) return;
                slp.leftMargin = left;
                slp.topMargin = top;
                slp.height = height;
                v.post(v::requestLayout);
            });
            root.addView(slot, slp);
        } else root.addView(card, clp);

        TextView m = null;
        if (message != null) {
            m = new TextView(c);
            messageView = m;
            if (within == null) m.setGravity(Gravity.CENTER_HORIZONTAL);
            m.setText(message);
            m.setTextColor(GameUi.INK);
            m.setTextSize(17);
            m.setLineSpacing(0, 1.1f);
        }
        boolean inline = false;
        if (title != null) {
            GameUi.OutlinedText t = new GameUi.OutlinedText(c);
            t.setText(title);
            t.setTextColor(Color.WHITE);
            t.setTextSize(22);
            t.setTypeface(Typeface.create("sans-serif-black", Typeface.NORMAL));
            t.setPadding(px(24), px(6), px(26), px(12));  // (the plate leaves its shadow's room below)
            t.setBackground(new GameUi.TabPlate(c));
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-2, -2);
            lp.bottomMargin = px(14);
            if (bare || within == null) lp.gravity = Gravity.CENTER_HORIZONTAL;
            int most = (within != null ? within.width() : maxW) - card.getPaddingLeft() - card.getPaddingRight() - (info == null ? 0 : px(68));
            t.measure(View.MeasureSpec.UNSPECIFIED, View.MeasureSpec.UNSPECIFIED);
            if (info != null) {
                t.setMaxWidth(most);
                t.measure(View.MeasureSpec.UNSPECIFIED, View.MeasureSpec.UNSPECIFIED);
            }
            int room = (within != null ? within.width() : maxW) - card.getPaddingLeft() - card.getPaddingRight() - t.getMeasuredWidth() - px(20)
                    - (info == null ? 0 : px(68));
            int lines = 0;
            if (m != null && room > 0) {
                m.measure(View.MeasureSpec.makeMeasureSpec(room, View.MeasureSpec.EXACTLY), View.MeasureSpec.UNSPECIFIED);
                lines = m.getLineCount();
            }
            inline = DialogLook.inline(content != null, lines);
            if (info == null && !inline) card.addView(t, lp);
            else {
                LinearLayout head = new LinearLayout(c);
                head.setGravity(Gravity.CENTER_VERTICAL);
                lp.bottomMargin = 0;
                head.addView(t, lp);
                if (inline) {
                    LinearLayout.LayoutParams mlp = info == null ? new LinearLayout.LayoutParams(-2, -2) : new LinearLayout.LayoutParams(0, -2, 1);
                    mlp.leftMargin = px(20);
                    mlp.bottomMargin = px(6);
                    head.addView(m, mlp);
                } else head.addView(new View(c), new LinearLayout.LayoutParams(0, 1, 1));
                if (info != null) {
                    android.widget.ImageView i = new android.widget.ImageView(c);
                    GameUi.pictureButton(i, R.drawable.setup_info);
                    android.graphics.drawable.GradientDrawable ring = new android.graphics.drawable.GradientDrawable();
                    ring.setShape(android.graphics.drawable.GradientDrawable.OVAL);
                    ring.setStroke(px(4), GameUi.YELLOW);
                    i.setForeground(GameUi.states(new android.graphics.drawable.ColorDrawable(0), ring));
                    i.setContentDescription(c.getString(R.string.setup_details));
                    i.setOnClickListener(v -> info.run());
                    LinearLayout.LayoutParams ilp = new LinearLayout.LayoutParams(px(52), px(52));
                    ilp.leftMargin = px(16);
                    head.addView(i, ilp);
                }
                LinearLayout.LayoutParams hlp = new LinearLayout.LayoutParams(info == null ? -2 : -1, -2);
                hlp.bottomMargin = inline ? 0 : px(14);
                if (info == null || within == null) hlp.gravity = Gravity.CENTER_HORIZONTAL;
                card.addView(head, hlp);
            }
        }

        // message and content scroll together when they don't fit; the toggles and the buttons stay in view below
        body = new LinearLayout(c);
        body.setOrientation(LinearLayout.VERTICAL);
        if (m != null && !inline) body.addView(m, new LinearLayout.LayoutParams(-1, -2));
        if (content != null) body.addView(content, new LinearLayout.LayoutParams(-1, -2));
        ScrollView scroll = new ScrollView(c) {
            @Override
            protected void onMeasure(int wSpec, int hSpec) {  // at most 55% of the screen
                // (less when the card shrinks it to keep the buttons in view: a tall 20:9 phone at its default
                // display size pushed them out of the card, issue #59)
                int cap = (int) (screenH * 0.55f);
                if (MeasureSpec.getMode(hSpec) == MeasureSpec.UNSPECIFIED || MeasureSpec.getSize(hSpec) > cap)
                    hSpec = MeasureSpec.makeMeasureSpec(cap, MeasureSpec.AT_MOST);
                super.onMeasure(wSpec, hSpec);
            }
        };
        GameUi.themeScroll(scroll);
        scroll.addView(body);
        // (more than a few: they scroll with the message, else they and the buttons would not fit a phone held
        // sideways, the GamePad device's menu)
        boolean scrollToggles = toggles.size() > 3;
        boolean scrolls = !bare && (!inline || scrollToggles);
        this.scroll = scrolls ? scroll : null;
        if (scrolls) card.addView(scroll, new LinearLayout.LayoutParams(-1, -2, 1));
        for (Object[] t : toggles) {
            View r = toggleRow(t);
            rows.add(r);
            if (scrollToggles) body.addView(r);
            else card.addView(r);
        }

        if (!buttons.isEmpty()) {
            // right-aligned like before; buttons that don't fit go on to a second row (never cut off)
            GameUi.ButtonRows row = new GameUi.ButtonRows(c, px(12));
            row.centre = centred || bare || within == null;
            java.util.Set<Integer> drawRed = DialogLook.red(cancels, red);
            for (int i = 0; i < buttons.size(); i++) {
                Object[] b = buttons.get(i);
                Runnable run = (Runnable) b[1];
                // the last button confirms: green (a lone OK too)
                boolean cancel = cancels.contains(i);
                TextView v = GameUi.artButton(c, (String) b[0], x -> {
                    sound(cancel ? MenuSounds.CANCEL : MenuSounds.DECIDE);
                    dismiss();
                    if (run != null) run.run();
                }, i == primaryIndex());
                if (drawRed.contains(i)) GameUi.redButton(v);
                else if (within == null && !cancel) GameUi.grows(v);
                v.setMinWidth(px(130));
                if (!(Boolean) b[2]) {
                    v.setEnabled(false);
                    v.setFocusable(false);
                    v.setAlpha(0.4f);
                }
                buttonViews.add(v);
                row.addView(v, new ViewGroup.LayoutParams(-2, px(52)));
            }
            LinearLayout.LayoutParams rowLp = new LinearLayout.LayoutParams(-1, -2);
            rowLp.topMargin = px(18);
            card.addView(row, rowLp);
            toggled();
        }
        if (within == null) {
            int inner = 0;
            if (messageView != null) inner = (int) Math.ceil(android.text.Layout.getDesiredWidth(message, messageView.getPaint()));
            for (int i = 0; i < card.getChildCount(); i++) {
                View v = card.getChildAt(i);
                if (v == scroll) continue;
                v.measure(View.MeasureSpec.UNSPECIFIED, View.MeasureSpec.UNSPECIFIED);
                inner = Math.max(inner, v.getMeasuredWidth());
            }
            if (content != null) {
                content.measure(View.MeasureSpec.UNSPECIFIED, View.MeasureSpec.UNSPECIFIED);
                inner = Math.max(inner, content.getMeasuredWidth());
            }
            int wanted = inner + card.getPaddingLeft() + card.getPaddingRight() + scroll.getPaddingLeft() + scroll.getPaddingRight();
            clp.width = bare ? Math.min(maxW, wanted) : Math.max(Math.min(maxW, px(420)), Math.min(maxW, wanted));
        }
        wordsOnly = rows.isEmpty() && !buttonViews.isEmpty() && !body.hasFocusable();
        if (wordsOnly) scroll.setFocusable(false);
        return root;
    }

    private View toggleRow(Object[] t) {
        Context c = getContext();
        boolean[] on = (boolean[]) t[1];
        LinearLayout r = new LinearLayout(c);
        r.setGravity(Gravity.CENTER_VERTICAL);
        r.setPadding(px(18), px(8), px(14), px(8));
        r.setMinimumHeight(px(54));
        r.setFocusable(true);
        r.setDefaultFocusHighlightEnabled(false);
        r.setBackground(GameUi.slotStates(c));
        TextView l = new TextView(c);
        l.setText((CharSequence) t[0]);
        l.setTextColor(GameUi.INK);
        l.setTextSize(17);
        r.addView(l, new LinearLayout.LayoutParams(0, -2, 1));
        TextView[] pill = {GameUi.pill(c, on[0])};  // (the one shown: each tap replaces it)
        r.addView(pill[0], new LinearLayout.LayoutParams(px(92), px(38)));
        r.setOnClickListener(v -> {
            on[0] = !on[0];
            ((Toggle) t[2]).set(on[0]);
            r.removeView(pill[0]);
            pill[0] = GameUi.pill(c, on[0]);
            r.addView(pill[0], new LinearLayout.LayoutParams(px(92), px(38)));
            toggled();
        });
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, -2);
        lp.topMargin = px(8);
        r.setLayoutParams(lp);
        return r;
    }

    // the lower and right buttons pressed here: a release whose press came before the dialog (one shown by a press)
    // does nothing
    private final java.util.Set<Integer> downHere = new java.util.HashSet<>();

    @Override
    public boolean onKeyDown(int code, KeyEvent e) {
        if (code == KeyEvent.KEYCODE_BUTTON_A || code == KeyEvent.KEYCODE_BUTTON_B) {  // acted on release
            if (e.getRepeatCount() == 0) downHere.add(code);
            return true;
        }
        return super.onKeyDown(code, e);
    }

    @Override
    public boolean onKeyUp(int code, KeyEvent e) {
        if ((code == KeyEvent.KEYCODE_BUTTON_A || code == KeyEvent.KEYCODE_BUTTON_B) && !downHere.remove(code)) return true;
        if (code == Pads.menuBack(e.getDevice())) {
            if (cancelable) {
                sound(MenuSounds.CANCEL);
                cancel();
            }
            return true;
        }
        if (code == Pads.menuSelect(e.getDevice())) {
            View f = getCurrentFocus();
            if (f != null) f.performClick();
            return true;
        }
        return super.onKeyUp(code, e);
    }
}
