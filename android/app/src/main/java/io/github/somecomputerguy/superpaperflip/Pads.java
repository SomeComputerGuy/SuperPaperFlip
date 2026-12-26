package io.github.somecomputerguy.superpaperflip;

import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;

import java.util.HashMap;
import java.util.Map;

/** Controllers: their buttons by place, as input::PadButton numbers them (runtime/src/input/controls.h), and sticks. */
final class Pads {
    private static final int SOUTH = 1, EAST = 1 << 1, WEST = 1 << 2, NORTH = 1 << 3, UP = 1 << 4, DOWN = 1 << 5, LEFT = 1 << 6, RIGHT = 1 << 7,
            L1 = 1 << 8, R1 = 1 << 9, L2 = 1 << 10, R2 = 1 << 11, START = 1 << 12, SELECT = 1 << 13, EAST_A = 1 << 14;
    private static final float PRESSED = 0.5f;

    private static final class Pad {
        int keys, axes;  // the same button may come as a key, as an axis or as both
        float lx, ly, rx, ry;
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

    // The buttons of the AYN Thor and Odin say what is printed on them, not where they are: A is on the right.
    private static boolean letters(InputDevice d) { return d != null && d.getVendorId() == 0x2020 && d.getProductId() == 0x0111; }

    // Android names the buttons of Nintendo's controllers by their place, so that the A on the right is its BUTTON_B.
    private static boolean nintendo(InputDevice d) { return d != null && d.getVendorId() == 0x057E; }

    /** the button that selects in the app's pages and dialogs: the one that says A (or the lower one); B (or the right one) goes back */
    static int menuSelect(InputDevice d) { return nintendo(d) ? KeyEvent.KEYCODE_BUTTON_B : KeyEvent.KEYCODE_BUTTON_A; }

    static int menuBack(InputDevice d) { return nintendo(d) ? KeyEvent.KEYCODE_BUTTON_A : KeyEvent.KEYCODE_BUTTON_B; }

    /** These two on a page, as Android's own keys; null: nothing happens (going back would leave the app). */
    static KeyEvent pageKey(KeyEvent e, boolean back) {
        final int code = e.getKeyCode();
        if (code != KeyEvent.KEYCODE_BUTTON_A && code != KeyEvent.KEYCODE_BUTTON_B) return e;
        final boolean select = code == menuSelect(e.getDevice());
        if (!select && !back) return null;
        return new KeyEvent(e.getDownTime(), e.getEventTime(), e.getAction(), select ? KeyEvent.KEYCODE_DPAD_CENTER : KeyEvent.KEYCODE_BACK,
                e.getRepeatCount(), e.getMetaState(), e.getDeviceId(), e.getScanCode(), e.getFlags(), e.getSource());
    }

    private static int button(InputDevice d, int code) {
        final boolean letters = letters(d);
        switch (code) {
            case KeyEvent.KEYCODE_BUTTON_A: return letters ? EAST : SOUTH;
            case KeyEvent.KEYCODE_BUTTON_B: return letters ? SOUTH : EAST;
            case KeyEvent.KEYCODE_BUTTON_X: return letters ? NORTH : WEST;
            case KeyEvent.KEYCODE_BUTTON_Y: return letters ? WEST : NORTH;
            case KeyEvent.KEYCODE_BUTTON_L1: return L1;
            case KeyEvent.KEYCODE_BUTTON_R1: return R1;
            case KeyEvent.KEYCODE_BUTTON_L2: return L2;
            case KeyEvent.KEYCODE_BUTTON_R2: return R2;
            case KeyEvent.KEYCODE_BUTTON_START: return START;
            case KeyEvent.KEYCODE_BUTTON_SELECT: case KeyEvent.KEYCODE_BACK: return SELECT;
            case KeyEvent.KEYCODE_DPAD_UP: return UP;
            case KeyEvent.KEYCODE_DPAD_DOWN: return DOWN;
            case KeyEvent.KEYCODE_DPAD_LEFT: return LEFT;
            case KeyEvent.KEYCODE_DPAD_RIGHT: return RIGHT;
            default: return 0;
        }
    }

    /** true if it was a controller's button */
    boolean key(KeyEvent e) {
        final InputDevice d = e.getDevice();
        if (!isPad(d) || (e.getAction() != KeyEvent.ACTION_DOWN && e.getAction() != KeyEvent.ACTION_UP)) return false;
        int button = button(d, e.getKeyCode());
        if (button == EAST && (nintendo(d) || letters(d))) button = EAST_A;  // it says A
        if (button == 0) return false;
        final Pad p = pads.computeIfAbsent(e.getDeviceId(), k -> new Pad());
        p.keys = e.getAction() == KeyEvent.ACTION_DOWN ? p.keys | button : p.keys & ~button;
        send();
        return true;
    }

    boolean motion(MotionEvent e) {
        final InputDevice d = e.getDevice();
        if (!isPad(d) || e.getAction() != MotionEvent.ACTION_MOVE) return false;
        final Pad p = pads.computeIfAbsent(e.getDeviceId(), k -> new Pad());
        // the right stick is Z and RZ on most controllers, RX and RY on some
        final boolean z = d.getMotionRange(MotionEvent.AXIS_Z) != null && d.getMotionRange(MotionEvent.AXIS_RZ) != null;
        p.lx = e.getAxisValue(MotionEvent.AXIS_X);
        p.ly = e.getAxisValue(MotionEvent.AXIS_Y);
        p.rx = e.getAxisValue(z ? MotionEvent.AXIS_Z : MotionEvent.AXIS_RX);
        p.ry = e.getAxisValue(z ? MotionEvent.AXIS_RZ : MotionEvent.AXIS_RY);
        final float x = e.getAxisValue(MotionEvent.AXIS_HAT_X), y = e.getAxisValue(MotionEvent.AXIS_HAT_Y);
        p.axes = (x < -PRESSED ? LEFT : x > PRESSED ? RIGHT : 0) | (y < -PRESSED ? UP : y > PRESSED ? DOWN : 0);
        if (Math.max(e.getAxisValue(MotionEvent.AXIS_LTRIGGER), e.getAxisValue(MotionEvent.AXIS_BRAKE)) > PRESSED) p.axes |= L2;
        if (Math.max(e.getAxisValue(MotionEvent.AXIS_RTRIGGER), e.getAxisValue(MotionEvent.AXIS_GAS)) > PRESSED) p.axes |= R2;
        send();
        return true;
    }

    void gone(int device) {
        if (pads.remove(device) != null) send();
    }

    /** nothing is held any more: the app does not hear of it while it is behind others */
    void release() {
        pads.clear();
        send();
    }

    private void send() {
        int buttons = 0;
        float lx = 0, ly = 0, rx = 0, ry = 0;
        for (Pad p : pads.values()) {
            buttons |= p.keys | p.axes;
            lx = further(lx, p.lx);
            ly = further(ly, p.ly);
            rx = further(rx, p.rx);
            ry = further(ry, p.ry);
        }
        Native.setPad(buttons, lx, ly, rx, ry);
    }

    private static float further(float a, float b) { return Math.abs(b) > Math.abs(a) ? b : a; }
}
