package io.github.somecomputerguy.superpaperflip;

import android.content.Context;
import android.content.SharedPreferences;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

/** Which button of one controller does what in the game: `map` has a key code for each function, 0 for none. */
final class InputMapper {
    static final int JUMP = 0, PIXL = 1, FLIP_TOO = 2, QUICK = 3, FLIP = 4, SHAKE = 5, SHAKE_TOO = 6, POINTER = 7, OPTIONS = 8, PLUS = 9, OPTIONS_TOO = 10,
            UP = 11, DOWN = 12, LEFT = 13, RIGHT = 14, FUNCTIONS = 15;
    private static final int[] DEFAULT = {KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_BUTTON_R1, KeyEvent.KEYCODE_BUTTON_X,
            KeyEvent.KEYCODE_BUTTON_Y, KeyEvent.KEYCODE_BUTTON_L2, KeyEvent.KEYCODE_BUTTON_R2, KeyEvent.KEYCODE_BUTTON_L1, KeyEvent.KEYCODE_BUTTON_START,
            KeyEvent.KEYCODE_BUTTON_SELECT, 0, KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_DOWN, KeyEvent.KEYCODE_DPAD_LEFT,
            KeyEvent.KEYCODE_DPAD_RIGHT};
    // the four on the right, where the key codes say what is printed on them instead of where they are
    private static final int[] LETTERS = {KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BUTTON_R1, KeyEvent.KEYCODE_BUTTON_Y, KeyEvent.KEYCODE_BUTTON_X};
    // the bits of input::PadButton that do it (runtime/src/input/layout.h). PLUS is the game's menu. The game's code is
    // changed for that: its "-" opens the menu, as "+" does on a Wii, and the page of the Remote's buttons is left out
    private static final int[] BITS = {1 << 1, 1, 1 << 9, 1 << 2, 1 << 3, 1 << 10, 1 << 11, 1 << 8, 0, 1 << 13, 0, 1 << 4, 1 << 5, 1 << 6, 1 << 7};

    // as the options list them
    static final int[] ORDER = {JUMP, PIXL, FLIP, FLIP_TOO, QUICK, POINTER, SHAKE, SHAKE_TOO, PLUS, OPTIONS, OPTIONS_TOO, UP, DOWN, LEFT, RIGHT};

    static final String SETTING = "buttons";
    // before a saved map; an older one is from when "+" opened the game's menu, "-" the options and the left stick, pressed, the options, too
    private static final String NOW = "3:";

    final int[] map = new int[FUNCTIONS];
    private final boolean letters, nintendo, sony, xbox, shield, rightStick;
    private final String key;  // of the setting

    /** `d`: the controller, or null */
    InputMapper(SharedPreferences p, InputDevice d) {
        letters = letters(d);
        nintendo = nintendo(d);
        sony = sony(d);
        xbox = xbox(d);
        shield = d != null && d.getVendorId() == 0x0955;  // NVIDIA's own
        rightStick = d != null && rightStick(d);
        key = d == null ? SETTING : SETTING + "@" + d.getDescriptor();
        load(p.getString(key, d == null || letters ? "" : p.getString(SETTING, "")));
    }

    // The buttons of the AYN Thor and Odin say what is printed on them, not where they are: A is on the right.
    static boolean letters(InputDevice d) { return d != null && d.getVendorId() == 0x2020 && d.getProductId() == 0x0111; }

    // Android names the buttons of Nintendo's controllers by their place, so that the A on the right is its BUTTON_B.
    static boolean nintendo(InputDevice d) { return d != null && d.getVendorId() == 0x057E; }

    private static boolean xbox(InputDevice d) {
        if (d == null) return false;
        return d.getVendorId() == 0x045E || (d.getName() != null && d.getName().toLowerCase(java.util.Locale.ROOT).contains("xbox"));
    }

    /** Has the game show this controller's buttons, or its own for one whose letters are not known. */
    void show() {
        if (!nintendo && !sony && !xbox && !shield && !letters) {
            hide();
            return;
        }
        Native.setButtonMarks(shown(JUMP), shown(PIXL), shown(map[FLIP] != 0 ? FLIP : FLIP_TOO), xbox ? 1 : sony ? 2 : 0);
    }

    static void hide() { Native.setButtonMarks("", "", "", 0); }

    private String shown(int i) { return map[i] == 0 ? "" : mark(i); }

    static boolean rightStick(InputDevice d) {
        return (d.getMotionRange(MotionEvent.AXIS_Z) != null && d.getMotionRange(MotionEvent.AXIS_RZ) != null)
                || (d.getMotionRange(MotionEvent.AXIS_RX) != null && d.getMotionRange(MotionEvent.AXIS_RY) != null);
    }

    private static boolean sony(InputDevice d) {
        if (d == null) return false;
        String n = d.getName() == null ? "" : d.getName().toLowerCase(java.util.Locale.ROOT);
        return d.getVendorId() == 0x054C || n.contains("dualsense") || n.contains("dualshock") || n.contains("playstation");
    }

    private void preset() {
        System.arraycopy(DEFAULT, 0, map, 0, FUNCTIONS);
        if (letters) System.arraycopy(LETTERS, 0, map, 0, LETTERS.length);
        if (rightStick) map[POINTER] = 0;  // the stick points
    }

    private void load(String s) {
        preset();
        final boolean older = !s.startsWith(NOW);
        String[] f = s.substring(s.indexOf(':') + 1).split(",");
        if (f.length != FUNCTIONS) return;
        try {
            for (int i = 0; i < FUNCTIONS; i++) map[i] = Integer.parseInt(f[i].trim());
        } catch (NumberFormatException e) {
            preset();
            return;
        }
        if (older && map[OPTIONS] == KeyEvent.KEYCODE_BUTTON_SELECT && map[PLUS] == KeyEvent.KEYCODE_BUTTON_START) {
            map[OPTIONS] = DEFAULT[OPTIONS];
            map[PLUS] = DEFAULT[PLUS];
        }
        if (older && map[OPTIONS_TOO] == KeyEvent.KEYCODE_BUTTON_THUMBL) map[OPTIONS_TOO] = 0;
    }

    private void save(SharedPreferences p) {
        StringBuilder b = new StringBuilder(NOW);
        for (int i = 0; i < FUNCTIONS; i++) b.append(i == 0 ? "" : ",").append(map[i]);
        p.edit().putString(key, b.toString()).apply();
    }

    boolean isDefault() {
        int[] now = map.clone();
        preset();
        boolean same = Arrays.equals(now, map);
        System.arraycopy(now, 0, map, 0, FUNCTIONS);
        return same;
    }

    void reset(SharedPreferences p) {
        preset();
        save(p);
    }

    /** Function i goes to the button `code`; the function that had it gets i's old button, or a free one when i had none. */
    void assign(SharedPreferences p, int i, int code) {
        final int before = map[i] != 0 ? map[i] : free(i);
        for (int j = 0; j < FUNCTIONS; j++) if (j != i && map[j] == code) map[j] = before;
        map[i] = code;
        save(p);
    }

    private int free(int i) {
        if (DEFAULT[i] != 0 && function(DEFAULT[i]) < 0) return DEFAULT[i];
        for (int code : DEFAULT) if (code != 0 && function(code) < 0) return code;
        for (int code : new int[] {KeyEvent.KEYCODE_BUTTON_THUMBL, KeyEvent.KEYCODE_BUTTON_THUMBR}) if (function(code) < 0) return code;
        return 0;
    }

    /** the function of a button, -1: none */
    int function(int code) {
        if (code == KeyEvent.KEYCODE_BACK) code = KeyEvent.KEYCODE_BUTTON_SELECT;  // some controllers send BACK for View
        for (int i = 0; i < FUNCTIONS; i++) if (code != 0 && map[i] == code) return i;
        return -1;
    }

    static int bits(int function) { return function < 0 ? 0 : BITS[function]; }

    /** a button that a function can have (not Home / Guide, which opens the menu) */
    static boolean assignable(int code) {
        return code != KeyEvent.KEYCODE_BUTTON_MODE && code != KeyEvent.KEYCODE_HOME
                && (KeyEvent.isGamepadButton(code) || code == KeyEvent.KEYCODE_BACK || code == KeyEvent.KEYCODE_DPAD_UP || code == KeyEvent.KEYCODE_DPAD_DOWN
                        || code == KeyEvent.KEYCODE_DPAD_LEFT || code == KeyEvent.KEYCODE_DPAD_RIGHT);
    }

    private static final float PRESSED = 0.5f;

    /** The buttons that are axes and held now: triggers as L2 and R2, a hat as the directional pad. */
    static List<Integer> analogButtons(MotionEvent e) {
        List<Integer> l = new ArrayList<>();
        if (Math.max(e.getAxisValue(MotionEvent.AXIS_LTRIGGER), e.getAxisValue(MotionEvent.AXIS_BRAKE)) > PRESSED) l.add(KeyEvent.KEYCODE_BUTTON_L2);
        if (Math.max(e.getAxisValue(MotionEvent.AXIS_RTRIGGER), e.getAxisValue(MotionEvent.AXIS_GAS)) > PRESSED) l.add(KeyEvent.KEYCODE_BUTTON_R2);
        float x = e.getAxisValue(MotionEvent.AXIS_HAT_X), y = e.getAxisValue(MotionEvent.AXIS_HAT_Y);
        if (x < -PRESSED) l.add(KeyEvent.KEYCODE_DPAD_LEFT);
        if (x > PRESSED) l.add(KeyEvent.KEYCODE_DPAD_RIGHT);
        if (y < -PRESSED) l.add(KeyEvent.KEYCODE_DPAD_UP);
        if (y > PRESSED) l.add(KeyEvent.KEYCODE_DPAD_DOWN);
        return l;
    }

    /** what each function is called */
    static String[] names(Context c) {
        String[] n = c.getResources().getStringArray(R.array.pad_functions);
        n[FLIP_TOO] = c.getString(R.string.pad_second, n[FLIP]);
        n[SHAKE_TOO] = c.getString(R.string.pad_second, n[SHAKE]);
        n[OPTIONS_TOO] = c.getString(R.string.pad_second, n[OPTIONS]);
        return n;
    }

    /** the same, and the right stick where it does it */
    String mark(Context c, int i) { return i == POINTER && map[i] == 0 && rightStick ? c.getString(R.string.pad_right_stick) : mark(i); }

    /** what is printed on the button of function i */
    String mark(int i) {
        switch (map[i]) {
            case 0: return "\u2014";
            case KeyEvent.KEYCODE_BUTTON_A: return sony ? "\u2715" : nintendo ? "B" : "A";
            case KeyEvent.KEYCODE_BUTTON_B: return sony ? "\u25CB" : nintendo ? "A" : "B";
            case KeyEvent.KEYCODE_BUTTON_X: return sony ? "\u25A1" : nintendo ? "Y" : "X";
            case KeyEvent.KEYCODE_BUTTON_Y: return sony ? "\u25B3" : nintendo ? "X" : "Y";
            case KeyEvent.KEYCODE_BUTTON_L1: return nintendo ? "L" : sony ? "L1" : "LB";
            case KeyEvent.KEYCODE_BUTTON_R1: return nintendo ? "R" : sony ? "R1" : "RB";
            case KeyEvent.KEYCODE_BUTTON_L2: return nintendo ? "ZL" : sony ? "L2" : "LT";
            case KeyEvent.KEYCODE_BUTTON_R2: return nintendo ? "ZR" : sony ? "R2" : "RT";
            case KeyEvent.KEYCODE_BUTTON_SELECT: return nintendo ? "\u2013" : sony ? "Create" : "Select";
            case KeyEvent.KEYCODE_BUTTON_START: return nintendo ? "+" : sony ? "Options" : "Start";
            case KeyEvent.KEYCODE_BUTTON_THUMBL: return "L3";
            case KeyEvent.KEYCODE_BUTTON_THUMBR: return "R3";
            case KeyEvent.KEYCODE_DPAD_UP: return "\u2191";
            case KeyEvent.KEYCODE_DPAD_DOWN: return "\u2193";
            case KeyEvent.KEYCODE_DPAD_LEFT: return "\u2190";
            case KeyEvent.KEYCODE_DPAD_RIGHT: return "\u2192";
            default: return KeyEvent.keyCodeToString(map[i]).replace("KEYCODE_", "").replace('_', ' ');
        }
    }
}
