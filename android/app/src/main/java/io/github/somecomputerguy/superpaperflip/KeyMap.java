package io.github.somecomputerguy.superpaperflip;

import android.content.Context;
import android.content.SharedPreferences;
import android.view.InputDevice;
import android.view.KeyCharacterMap;
import android.view.KeyEvent;
import android.view.MotionEvent;

import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/** Which key or mouse button does what in the game. The left mouse button points, as a finger does; Escape opens the options. */
final class KeyMap {
    static final int MOUSE = 1000, MOUSE_MIDDLE = MOUSE + 2, MOUSE_RIGHT = MOUSE + 3, MOUSE_BACK = MOUSE + 4, MOUSE_FORWARD = MOUSE + 5, WHEEL_UP = 1100, WHEEL_DOWN = 1101;
    private static final String SETTING = "keys";
    // which do it too until they are given to something else
    private static final int[][] MORE = {{InputMapper.JUMP, KeyEvent.KEYCODE_K}, {InputMapper.PLUS, KeyEvent.KEYCODE_NUMPAD_ENTER}, {InputMapper.PLUS, KeyEvent.KEYCODE_DEL},
            {InputMapper.UP, KeyEvent.KEYCODE_W}, {InputMapper.DOWN, KeyEvent.KEYCODE_S}, {InputMapper.LEFT, KeyEvent.KEYCODE_A}, {InputMapper.RIGHT, KeyEvent.KEYCODE_D}};

    final ButtonMap map = new ButtonMap(usual());

    private static int[] usual() {
        final int[] u = new int[InputMapper.FUNCTIONS];
        u[InputMapper.JUMP] = KeyEvent.KEYCODE_SPACE;
        u[InputMapper.PIXL] = KeyEvent.KEYCODE_J;
        u[InputMapper.FLIP] = KeyEvent.KEYCODE_F;
        u[InputMapper.FLIP_TOO] = KeyEvent.KEYCODE_I;
        u[InputMapper.QUICK] = KeyEvent.KEYCODE_L;
        u[InputMapper.SHAKE] = KeyEvent.KEYCODE_R;
        u[InputMapper.POINTER] = KeyEvent.KEYCODE_Q;
        u[InputMapper.PLUS] = KeyEvent.KEYCODE_ENTER;
        u[InputMapper.UP] = KeyEvent.KEYCODE_DPAD_UP;
        u[InputMapper.DOWN] = KeyEvent.KEYCODE_DPAD_DOWN;
        u[InputMapper.LEFT] = KeyEvent.KEYCODE_DPAD_LEFT;
        u[InputMapper.RIGHT] = KeyEvent.KEYCODE_DPAD_RIGHT;
        u[InputMapper.LEVEL_MAP] = KeyEvent.KEYCODE_M;
        return u;
    }

    KeyMap(SharedPreferences p) { map.load(p.getString(SETTING, "")); }

    void save(SharedPreferences p) { p.edit().putString(SETTING, map.stored()).apply(); }

    void reset() { map.set(map.usual); }

    /** -1: none */
    int function(int code) {
        final int f = map.owner(code);
        if (f >= 0) return f;
        for (int[] m : MORE) if (m[1] == code) return m[0];
        return -1;
    }

    static final int MOVE_UP = 1 << 8, MOVE_DOWN = 1 << 9, MOVE_LEFT = 1 << 10, MOVE_RIGHT = 1 << 11, CLOSER = 1 << 12, FARTHER = 1 << 13;

    int onMap(int code) {
        if (code == map.code[InputMapper.LEVEL_MAP]) return 0;
        return switch (code) {
            case KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_SPACE, KeyEvent.KEYCODE_NUMPAD_ENTER, KeyEvent.KEYCODE_DPAD_CENTER -> InputMapper.ACCEPTS;
            case KeyEvent.KEYCODE_ESCAPE, KeyEvent.KEYCODE_DEL -> InputMapper.LEAVES;
            case KeyEvent.KEYCODE_Y -> InputMapper.TO_MARIO;
            case KeyEvent.KEYCODE_X -> InputMapper.GUIDE;
            case KeyEvent.KEYCODE_DPAD_UP -> InputMapper.WAY_UP;
            case KeyEvent.KEYCODE_DPAD_DOWN -> InputMapper.WAY_DOWN;
            case KeyEvent.KEYCODE_DPAD_LEFT -> InputMapper.WAY_LEFT;
            case KeyEvent.KEYCODE_DPAD_RIGHT -> InputMapper.WAY_RIGHT;
            case KeyEvent.KEYCODE_W -> MOVE_UP;
            case KeyEvent.KEYCODE_S -> MOVE_DOWN;
            case KeyEvent.KEYCODE_A -> MOVE_LEFT;
            case KeyEvent.KEYCODE_D -> MOVE_RIGHT;
            case KeyEvent.KEYCODE_PAGE_UP, KeyEvent.KEYCODE_EQUALS, KeyEvent.KEYCODE_PLUS, KeyEvent.KEYCODE_NUMPAD_ADD -> CLOSER;
            case KeyEvent.KEYCODE_PAGE_DOWN, KeyEvent.KEYCODE_MINUS, KeyEvent.KEYCODE_NUMPAD_SUBTRACT -> FARTHER;
            default -> 0;
        };
    }

    private String mapMarks(int... codes) {
        final List<String> all = new ArrayList<>();
        for (int code : codes) if (onMap(code) != 0) all.add(key(code));
        return String.join(" ", all);
    }

    String[] mapMarks() {
        return new String[] {mapMarks(KeyEvent.KEYCODE_W, KeyEvent.KEYCODE_A, KeyEvent.KEYCODE_S, KeyEvent.KEYCODE_D), mapMarks(KeyEvent.KEYCODE_PAGE_UP, KeyEvent.KEYCODE_PAGE_DOWN), mapMarks(KeyEvent.KEYCODE_ENTER),
                mapMarks(KeyEvent.KEYCODE_Y), mapMarks(KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DPAD_RIGHT), mapMarks(KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_DOWN), mapMarks(KeyEvent.KEYCODE_ESCAPE).isEmpty() ? "" : "Esc",
                mapMarks(KeyEvent.KEYCODE_X)};
    }

    /** the names of what does it, too; "": nothing */
    String more(Context c, int function) {
        final List<String> all = new ArrayList<>();
        for (int[] m : MORE) if (m[0] == function && map.owner(m[1]) < 0) all.add(name(c, m[1]));
        return String.join(", ", all);
    }

    static boolean assignable(KeyEvent e) {
        final int code = e.getKeyCode();
        return !e.isSystem() && code != KeyEvent.KEYCODE_UNKNOWN && code != KeyEvent.KEYCODE_ESCAPE && code != KeyEvent.KEYCODE_DPAD_CENTER && code != KeyEvent.KEYCODE_ALT_LEFT
                && code != KeyEvent.KEYCODE_META_LEFT && code != KeyEvent.KEYCODE_META_RIGHT && !Pads.isPad(e.getDevice()) && !KeyEvent.isGamepadButton(code);
    }

    static boolean ofMouse(MotionEvent e) { return e.isFromSource(InputDevice.SOURCE_MOUSE); }

    /** the button other than the left one that the event presses or releases, 0: none */
    static int mouseButton(MotionEvent e) {
        if ((e.getActionMasked() != MotionEvent.ACTION_BUTTON_PRESS && e.getActionMasked() != MotionEvent.ACTION_BUTTON_RELEASE) || !ofMouse(e)) return 0;
        switch (e.getActionButton()) {
            case MotionEvent.BUTTON_SECONDARY: return MOUSE_RIGHT;
            case MotionEvent.BUTTON_TERTIARY: return MOUSE_MIDDLE;
            case MotionEvent.BUTTON_BACK: return MOUSE_BACK;
            case MotionEvent.BUTTON_FORWARD: return MOUSE_FORWARD;
            default: return 0;
        }
    }

    static int wheel(MotionEvent e) {
        final float way = e.getActionMasked() == MotionEvent.ACTION_SCROLL && ofMouse(e) ? e.getAxisValue(MotionEvent.AXIS_VSCROLL) : 0;
        return way > 0 ? WHEEL_UP : way < 0 ? WHEEL_DOWN : 0;
    }

    /** a press of another button than the left one, where it does something of its own: no touch */
    boolean ownClick(MotionEvent e) {
        final int b = e.getButtonState();
        if (!ofMouse(e) || (b & MotionEvent.BUTTON_PRIMARY) != 0) return false;
        return ((b & MotionEvent.BUTTON_SECONDARY) != 0 && map.owner(MOUSE_RIGHT) >= 0) || ((b & MotionEvent.BUTTON_TERTIARY) != 0 && map.owner(MOUSE_MIDDLE) >= 0)
                || ((b & MotionEvent.BUTTON_BACK) != 0 && map.owner(MOUSE_BACK) >= 0) || ((b & MotionEvent.BUTTON_FORWARD) != 0 && map.owner(MOUSE_FORWARD) >= 0);
    }

    /** the Back key that Android makes of a mouse button which does something of its own */
    boolean ownBack(KeyEvent e) { return (e.getSource() & InputDevice.SOURCE_MOUSE) == InputDevice.SOURCE_MOUSE && (map.owner(MOUSE_BACK) >= 0 || map.owner(MOUSE_RIGHT) >= 0); }

    static String name(Context c, int code) {
        switch (code) {
            case 0: return "\u2014";
            case MOUSE_RIGHT: return c.getString(R.string.mouse_right);
            case MOUSE_MIDDLE: return c.getString(R.string.mouse_middle);
            case WHEEL_UP: return c.getString(R.string.wheel_up);
            case WHEEL_DOWN: return c.getString(R.string.wheel_down);
            default: return code > MOUSE ? c.getString(R.string.mouse_other, String.valueOf(code - MOUSE)) : key(code);
        }
    }

    /** as computers show it */
    private static String key(int code) {
        switch (code) {
            case KeyEvent.KEYCODE_DPAD_UP: return "\u2191";
            case KeyEvent.KEYCODE_DPAD_DOWN: return "\u2193";
            case KeyEvent.KEYCODE_DPAD_LEFT: return "\u2190";
            case KeyEvent.KEYCODE_DPAD_RIGHT: return "\u2192";
            case KeyEvent.KEYCODE_SPACE: return "Space";
            case KeyEvent.KEYCODE_ENTER: return "Return";
            case KeyEvent.KEYCODE_NUMPAD_ENTER: return "Keypad Enter";
            case KeyEvent.KEYCODE_TAB: return "Tab";
            case KeyEvent.KEYCODE_DEL: return "Backspace";
            case KeyEvent.KEYCODE_FORWARD_DEL: return "Delete";
            case KeyEvent.KEYCODE_MOVE_HOME: return "Home";
            case KeyEvent.KEYCODE_MOVE_END: return "End";
            case KeyEvent.KEYCODE_PAGE_UP: return "PageUp";
            case KeyEvent.KEYCODE_PAGE_DOWN: return "PageDown";
            case KeyEvent.KEYCODE_SHIFT_LEFT: return "Left Shift";
            case KeyEvent.KEYCODE_SHIFT_RIGHT: return "Right Shift";
            case KeyEvent.KEYCODE_CTRL_LEFT: return "Left Ctrl";
            case KeyEvent.KEYCODE_CTRL_RIGHT: return "Right Ctrl";
            case KeyEvent.KEYCODE_ALT_RIGHT: return "Right Alt";
            default: break;
        }
        if (code >= KeyEvent.KEYCODE_NUMPAD_0 && code <= KeyEvent.KEYCODE_NUMPAD_9) return "Keypad " + (code - KeyEvent.KEYCODE_NUMPAD_0);
        final char c = KeyCharacterMap.load(KeyCharacterMap.VIRTUAL_KEYBOARD).getDisplayLabel(code);
        return c > ' ' ? String.valueOf(c) : words(code);
    }

    static String words(int code) {
        final StringBuilder b = new StringBuilder();
        for (String w : KeyEvent.keyCodeToString(code).replace("KEYCODE_", "").split("_"))
            if (!w.isEmpty()) b.append(b.length() == 0 ? "" : " ").append(w.charAt(0)).append(w.substring(1).toLowerCase(Locale.ROOT));
        return b.toString();
    }
}
