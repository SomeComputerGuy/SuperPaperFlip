package io.github.somecomputerguy.superpaperflip;

import android.content.SharedPreferences;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;

import java.util.HashMap;
import java.util.Map;

/** The controllers: their buttons go to the game as InputMapper says, and their sticks. */
final class Pads {
    private static final int NOBODY = -1;

    private static final class Pad {
        InputMapper map;
        boolean oneStick;
        final Map<Integer, Integer> keys = new HashMap<>();  // the buttons held and what they do; a change of `map` does not let go of them
        int axes;            // the same button may come as a key, as an axis or as both
        float lx, ly, rx, ry;
        boolean optionsAxis, optionsKey;  // the button for the options is held as an axis, as a key, in the game or in a menu
    }

    private final Map<Integer, Pad> pads = new HashMap<>();

    static boolean isPad(InputDevice d) {
        return d != null && (d.supportsSource(InputDevice.SOURCE_GAMEPAD) || d.supportsSource(InputDevice.SOURCE_JOYSTICK));
    }

    static boolean connected() {
        for (int id : InputDevice.getDeviceIds()) {
            final InputDevice d = InputDevice.getDevice(id);
            if (isPad(d) && !d.isVirtual()) return true;
        }
        return false;
    }

    /** the button that selects in the app's pages and dialogs: the one that jumps in the game, which is the right one, or the lower
     *  one if the player has changed that; the other of the two goes back */
    static int menuSelect(InputDevice d) {
        final MainActivity a = MainActivity.instance;
        return a != null && new InputMapper(a.prefs, d).map[InputMapper.JUMP] == KeyEvent.KEYCODE_BUTTON_A ? KeyEvent.KEYCODE_BUTTON_A : KeyEvent.KEYCODE_BUTTON_B;
    }

    static int menuBack(InputDevice d) { return menuSelect(d) == KeyEvent.KEYCODE_BUTTON_A ? KeyEvent.KEYCODE_BUTTON_B : KeyEvent.KEYCODE_BUTTON_A; }

    /** These two on a page, as Android's own keys; null: nothing happens (going back would leave the app). A controller that nobody has set
     *  up yet selects with either: its player may be used to the lower one. */
    static KeyEvent pageKey(SharedPreferences prefs, KeyEvent e, boolean back) {
        final int code = e.getKeyCode();
        if (code != KeyEvent.KEYCODE_BUTTON_A && code != KeyEvent.KEYCODE_BUTTON_B) return e;
        final InputDevice d = e.getDevice();
        final boolean unknown = isPad(d) && !InputMapper.nintendo(d) && !InputMapper.letters(d) && !prefs.contains(InputMapper.SETTING + "@" + d.getDescriptor());
        final boolean select = unknown || code == menuSelect(d);
        if (!select && !back) return null;
        return new KeyEvent(e.getDownTime(), e.getEventTime(), e.getAction(), select ? KeyEvent.KEYCODE_DPAD_CENTER : KeyEvent.KEYCODE_BACK,
                e.getRepeatCount(), e.getMetaState(), e.getDeviceId(), e.getScanCode(), e.getFlags(), e.getSource());
    }

    private final SharedPreferences prefs;
    private final Runnable options;
    private int last = NOBODY;  // the controller used last

    /** `options` hears when the button for them is pressed */
    Pads(SharedPreferences prefs, Runnable options) {
        this.prefs = prefs;
        this.options = options;
    }

    private Pad pad(int device) {
        final Pad p = pads.computeIfAbsent(device, k -> new Pad());
        if (p.map == null) {
            final InputDevice d = InputDevice.getDevice(device);
            p.map = new InputMapper(prefs, d);
            p.oneStick = d != null && !InputMapper.rightStick(d);
        }
        return p;
    }

    /** the controller whose buttons the options show: the one used last, else the first one; null: there is none */
    InputDevice device() {
        final InputDevice d = InputDevice.getDevice(last);
        if (isPad(d)) return d;
        for (int id : InputDevice.getDeviceIds()) {
            final InputDevice other = InputDevice.getDevice(id);
            if (isPad(other) && !other.isVirtual()) return other;
        }
        return null;
    }

    /** the buttons of device(); without one, those of every controller that has none of its own */
    InputMapper map() {
        final InputDevice d = device();
        return d == null ? new InputMapper(prefs, null) : pad(d.getId()).map;
    }

    /** they were changed */
    void changed() {
        for (Pad p : pads.values()) p.map = null;
        show();
    }

    /** the game's texts show the buttons of device() */
    void show() {
        if (device() == null) InputMapper.hide();
        else map().show();
    }

    private void used(int device) {
        if (device == last) return;
        last = device;
        show();
    }

    private int bits(Pad p, int code) {
        return InputMapper.bits(p.map.function(code));
    }

    private static boolean opensOptions(Pad p, int code) {
        final int f = p.map.function(code);
        return f == InputMapper.OPTIONS || f == InputMapper.OPTIONS_TOO;
    }

    /** Is it the button for the options, and was it pressed just now? It opens them and closes them. A trigger comes as a key and as an
     *  axis, one after the other when it is pulled slowly: that is one press. Hears every key, in the game and in the menus. */
    boolean optionsPressed(KeyEvent e) {
        if (!isPad(e.getDevice())) return false;
        final Pad p = pad(e.getDeviceId());
        if (!opensOptions(p, e.getKeyCode())) return false;
        p.optionsKey = e.getAction() == KeyEvent.ACTION_DOWN;
        return p.optionsKey && e.getRepeatCount() == 0 && !p.optionsAxis;
    }

    /** the same for its axes */
    private static boolean optionsPressed(Pad p, MotionEvent e) {
        final boolean before = p.optionsAxis;
        p.optionsAxis = optionsAxis(p, e);
        return p.optionsAxis && !before && !p.optionsKey;
    }

    private static boolean optionsAxis(Pad p, MotionEvent e) {
        for (int code : InputMapper.analogButtons(e)) if (opensOptions(p, code)) return true;
        return false;
    }

    /** true if it was a controller's button */
    boolean key(KeyEvent e) {
        final int code = e.getKeyCode();
        if (!isPad(e.getDevice()) || !InputMapper.assignable(code) || (e.getAction() != KeyEvent.ACTION_DOWN && e.getAction() != KeyEvent.ACTION_UP)) return false;
        final Pad p = pad(e.getDeviceId());
        used(e.getDeviceId());
        if (e.getAction() == KeyEvent.ACTION_UP) p.keys.remove(code);
        else if (e.getRepeatCount() == 0) p.keys.put(code, bits(p, code));
        send();
        if (optionsPressed(e)) options.run();
        return true;
    }

    /** true if a stick or a trigger was moved */
    boolean motion(MotionEvent e) {
        final InputDevice d = e.getDevice();
        if (!isPad(d) || e.getAction() != MotionEvent.ACTION_MOVE) return false;
        final Pad p = pad(e.getDeviceId());
        // the right stick is Z and RZ on most controllers, RX and RY on some
        final boolean z = d.getMotionRange(MotionEvent.AXIS_Z) != null && d.getMotionRange(MotionEvent.AXIS_RZ) != null;
        p.lx = e.getAxisValue(MotionEvent.AXIS_X);
        p.ly = e.getAxisValue(MotionEvent.AXIS_Y);
        p.rx = e.getAxisValue(z ? MotionEvent.AXIS_Z : MotionEvent.AXIS_RX);
        p.ry = e.getAxisValue(z ? MotionEvent.AXIS_RZ : MotionEvent.AXIS_RY);
        p.axes = 0;
        for (int code : InputMapper.analogButtons(e)) p.axes |= bits(p, code);
        send();
        if (optionsPressed(p, e)) options.run();
        return true;
    }

    /**
     * It was moved in a menu: a trigger that is still held when the menu closes was not pressed in the game.
     * true: a trigger that opens the options was pressed.
     */
    boolean movedInMenu(MotionEvent e) {
        if (!isPad(e.getDevice()) || e.getAction() != MotionEvent.ACTION_MOVE) return false;
        return optionsPressed(pad(e.getDeviceId()), e);
    }

    void gone(int device) {
        if (pads.remove(device) != null) send();
        show();
    }

    /** nothing is held any more: the app does not hear of it while it is behind others */
    void release() {
        pads.replaceAll((device, p) -> {
            final Pad now = new Pad();
            now.optionsAxis = p.optionsAxis;
            now.optionsKey = p.optionsKey;
            return now;
        });
        send();
    }

    private void send() {
        int buttons = 0;
        float lx = 0, ly = 0, rx = 0, ry = 0;
        boolean oneStick = false;
        for (Pad p : pads.values()) {
            int held = p.axes;
            for (int bits : p.keys.values()) held |= bits;
            buttons |= held;
            oneStick |= p.oneStick && (held & InputMapper.bits(InputMapper.POINTER)) != 0;
            lx = further(lx, p.lx);
            ly = further(ly, p.ly);
            rx = further(rx, p.rx);
            ry = further(ry, p.ry);
        }
        Native.setPad(buttons, lx, ly, rx, ry, oneStick);
    }

    private static float further(float a, float b) { return Math.abs(b) > Math.abs(a) ? b : a; }
}
