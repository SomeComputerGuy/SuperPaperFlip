package io.github.somecomputerguy.superpaperflip;

import android.content.Context;
import android.content.SharedPreferences;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;

import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/** Which button of one controller does what in the game, how far its sticks are pushed, and what its maker calls its buttons. */
final class InputMapper {
    static final int JUMP = 0, PIXL = 1, FLIP_TOO = 2, QUICK = 3, FLIP = 4, SHAKE = 5, SHAKE_TOO = 6, POINTER = 7, OPTIONS = 8, PLUS = 9, OPTIONS_TOO = 10,
            UP = 11, DOWN = 12, LEFT = 13, RIGHT = 14, POINT_UP = 15, POINT_DOWN = 16, POINT_LEFT = 17, POINT_RIGHT = 18, SAVE_STATE = 19, LOAD_STATE = 20, MUTE = 21, FAST = 22, NEXT_CHARACTER = 23, NEXT_PIXL = 24, LEVEL_MAP = 25, FUNCTIONS = 26;
    // the bits of input::PadButton that do it (runtime/src/input/layout.h). PLUS is the game's menu. The game's code is
    // changed for that: its "-" opens the menu, as "+" does on a Wii, and the page of the Remote's buttons is left out
    private static final int[] BITS = {1 << 1, 1, 1 << 9, 1 << 2, 1 << 3, 1 << 10, 1 << 11, 1 << 8, 0, 1 << 13, 0, 1 << 4, 1 << 5, 1 << 6, 1 << 7,
            0, 0, 0, 0, 0, 0, 0, 1 << 14, 0, 0, 0};

    // as the options list them
    static final int[] ORDER = {JUMP, PIXL, FLIP, FLIP_TOO, QUICK, POINTER, SHAKE, SHAKE_TOO, PLUS, LEVEL_MAP, OPTIONS, OPTIONS_TOO, UP, DOWN, LEFT, RIGHT,
            POINT_UP, POINT_DOWN, POINT_LEFT, POINT_RIGHT, FAST, NEXT_CHARACTER, NEXT_PIXL, SAVE_STATE, LOAD_STATE, MUTE};

    static final String SETTING = "buttons", STICKS = "sticks";
    // before a saved map; an older one is from when "+" opened the game's menu, "-" the options and the left stick, pressed, the options, too
    private static final String NOW = "3:";

    static final int OTHER = 0, SONY = 1, NINTENDO = 2, GAMECUBE = 3, NUMBERED = 4, XBOX = 5, XBOX_360 = 6, PS4 = 7, PS3 = 8;

    final ButtonMap map;
    final int maker;
    final int[] sticks = {15, 100, 15, 100};  // dead zone and full push of the left stick, then of the right one, percent
    private final boolean letters, known, any, rightStick;
    final boolean wiiRemote;
    private final String own;  // of its settings, after their names

    /** `d`: the controller, or null */
    InputMapper(SharedPreferences p, InputDevice d) {
        letters = letters(d);
        maker = maker(d);
        known = maker != OTHER || (d != null && d.getVendorId() == 0x0955);  // NVIDIA's own
        any = d == null;
        rightStick = d != null && rightStick(d) != null;
        wiiRemote = wiiRemote(d);
        own = d == null ? "" : "@" + d.getDescriptor();
        map = new ButtonMap(usual());
        load(p.getString(SETTING + own, d == null || letters || wiiRemote ? "" : p.getString(SETTING, "")));
        loadSticks(p.getString(STICKS + own, p.getString(STICKS, "")));
    }

    /** the four on the right by what is printed on them; PlayStation's signs and unknown ones: A at the bottom */
    private int[] usual() {
        final int[] u = new int[FUNCTIONS];
        System.arraycopy(new int[] {KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BUTTON_R1, KeyEvent.KEYCODE_BUTTON_Y, KeyEvent.KEYCODE_BUTTON_X, KeyEvent.KEYCODE_BUTTON_L2,
                KeyEvent.KEYCODE_BUTTON_R2, KeyEvent.KEYCODE_BUTTON_L1, KeyEvent.KEYCODE_BUTTON_START, KeyEvent.KEYCODE_BUTTON_SELECT, 0, KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_DOWN,
                KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DPAD_RIGHT}, 0, u, 0, ButtonMap.OLDER);
        final int a = marked("A"), b = marked("B"), x = marked("X"), y = marked("Y");
        if (a != 0 && b != 0 && x != 0 && y != 0) {
            u[JUMP] = a;
            u[PIXL] = b;
            u[FLIP] = x;
            u[QUICK] = y;
        }
        if (rightStick) u[POINTER] = 0;  // the stick points
        if (wiiRemote) {
            u[JUMP] = KeyEvent.KEYCODE_BUTTON_2;
            u[PIXL] = KeyEvent.KEYCODE_BUTTON_1;
            u[FLIP] = KeyEvent.KEYCODE_BUTTON_B;
            u[QUICK] = KeyEvent.KEYCODE_BUTTON_A;
            u[FLIP_TOO] = u[SHAKE] = u[SHAKE_TOO] = u[POINTER] = 0;
        } else if (rightStick) {
            u[LEVEL_MAP] = KeyEvent.KEYCODE_BUTTON_L1;
        } else {
            u[LEVEL_MAP] = u[FLIP_TOO];
            u[FLIP_TOO] = 0;
        }
        return u;
    }

    private static boolean wiiRemote(InputDevice d) { return nintendo(d) && named(d, "wii remote") && !named(d, "classic") && !named(d, "pro controller"); }

    static KeyEvent own(KeyEvent e) {
        if (e.getScanCode() == 0 || !wiiRemote(e.getDevice())) return e;
        final int code = switch (e.getScanCode()) {
            case 103 -> KeyEvent.KEYCODE_DPAD_LEFT;
            case 105 -> KeyEvent.KEYCODE_DPAD_DOWN;
            case 106 -> KeyEvent.KEYCODE_DPAD_UP;
            case 108 -> KeyEvent.KEYCODE_DPAD_RIGHT;
            case 257 -> KeyEvent.KEYCODE_BUTTON_1;
            case 258 -> KeyEvent.KEYCODE_BUTTON_2;
            case 304 -> KeyEvent.KEYCODE_BUTTON_B;
            case 305 -> KeyEvent.KEYCODE_BUTTON_A;
            case 407 -> KeyEvent.KEYCODE_BUTTON_START;
            case 412 -> KeyEvent.KEYCODE_BUTTON_SELECT;
            default -> e.getKeyCode();
        };
        return code == e.getKeyCode() ? e : new KeyEvent(e.getDownTime(), e.getEventTime(), e.getAction(), code, e.getRepeatCount(), e.getMetaState(), e.getDeviceId(), e.getScanCode(), e.getFlags(), e.getSource());
    }

    boolean together(int code) { return mapTogether(LEVEL_MAP) && (code == KeyEvent.KEYCODE_BUTTON_B || code == KeyEvent.KEYCODE_BUTTON_2); }

    int late() { return map.code[JUMP] == KeyEvent.KEYCODE_BUTTON_B ? KeyEvent.KEYCODE_BUTTON_2 : KeyEvent.KEYCODE_BUTTON_B; }

    boolean mapTogether(int function) { return wiiRemote && function == LEVEL_MAP && map.code[LEVEL_MAP] == 0; }

    static final int ACCEPTS = 1, LEAVES = 2, TO_MARIO = 4, GUIDE = 8, WAY_UP = 16, WAY_DOWN = 32, WAY_LEFT = 64, WAY_RIGHT = 128;

    private int onMapAt(int place) {
        final int select = selecting(), back = goingBack();
        int seen = 0;
        for (int f : new int[] {QUICK, FLIP, PIXL, JUMP}) {
            final int code = map.usual[f];
            if (code != select && code != back && seen++ == place) return code;
        }
        return 0;
    }

    int onMap(int code) {
        if (code == 0 || code == map.code[LEVEL_MAP]) return 0;
        if (code == selecting()) return ACCEPTS;
        if (code == goingBack()) return LEAVES;
        if (code == onMapAt(0)) return TO_MARIO;
        if (code == onMapAt(1)) return GUIDE;
        return switch (code) {
            case KeyEvent.KEYCODE_DPAD_UP -> WAY_UP;
            case KeyEvent.KEYCODE_DPAD_DOWN -> WAY_DOWN;
            case KeyEvent.KEYCODE_DPAD_LEFT -> WAY_LEFT;
            case KeyEvent.KEYCODE_DPAD_RIGHT -> WAY_RIGHT;
            default -> 0;
        };
    }

    private String mapMark(int code) { return code == map.code[LEVEL_MAP] ? "" : shortMark(code); }

    private String mapMarks(int one, int other) { return (mapMark(one) + " " + mapMark(other)).trim(); }

    String[] mapMarks(Context c) {
        return new String[] {wiiRemote ? "" : c.getString(R.string.stick_left), wiiRemote ? "" : rightStick ? c.getString(R.string.stick_right) : mapMarks(KeyEvent.KEYCODE_BUTTON_L2, KeyEvent.KEYCODE_BUTTON_R2), mapMark(selecting()), mapMark(onMapAt(0)),
                mapMarks(KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DPAD_RIGHT), mapMarks(KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_DOWN), mapMark(goingBack()), mapMark(onMapAt(1))};
    }

    /** the usual map, but the four on the right by their places on Nintendo's controllers */
    int[] byPlace() {
        final int[] m = map.usual.clone();
        if (wiiRemote) return m;
        final int[] function = new int[4];
        function[EAST] = JUMP;
        function[SOUTH] = PIXL;
        function[NORTH] = FLIP;
        function[WEST] = QUICK;
        for (int code : FACE) m[function[place(code)]] = code;
        return m;
    }

    private int marked(String letter) {
        for (int code : FACE) if (shortMark(code).equals(letter)) return code;
        return 0;
    }

    private static final int[] FACE = {KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BUTTON_X, KeyEvent.KEYCODE_BUTTON_Y};

    // The buttons of the AYN Thor and Odin say what is printed on them, not where they are: A is on the right.
    static boolean letters(InputDevice d) { return d != null && d.getVendorId() == 0x2020 && d.getProductId() == 0x0111; }

    // Android names the buttons of Nintendo's controllers by their place, so that the A on the right is its BUTTON_B.
    static boolean nintendo(InputDevice d) { return d != null && d.getVendorId() == 0x057E && !gameCube(d); }

    private static boolean named(InputDevice d, String part) { return d.getName() != null && d.getName().toLowerCase(Locale.ROOT).contains(part); }

    private static boolean gameCube(InputDevice d) { return (d.getVendorId() == 0x057E && (d.getProductId() == 0x0337 || d.getProductId() == 0x2073)) || named(d, "gamecube"); }

    private static int maker(InputDevice d) {
        if (d == null) return OTHER;
        if (madeBySony(d)) return sonyModel(d);
        if (gameCube(d)) return GAMECUBE;
        if (nintendo(d)) return NINTENDO;
        if (letters(d) || d.getVendorId() == 0x28DE) return NUMBERED;  // L1, R1, L2, R2; Valve
        if (d.getVendorId() != 0x045E) return named(d, "xbox 360") ? XBOX_360 : named(d, "xbox") ? XBOX : OTHER;
        switch (d.getProductId()) {  // as SDL tells them apart
            case 0x028E: case 0x028F: case 0x0291: case 0x02A0: case 0x02A1: case 0x02A2: case 0x02A9: case 0x0719: return XBOX_360;
            default: return XBOX;
        }
    }

    private static boolean madeBySony(InputDevice d) { return d.getVendorId() == 0x054C || named(d, "dualsense") || named(d, "dualshock") || named(d, "playstation"); }

    private static int sonyModel(InputDevice d) {
        final int product = d.getVendorId() == 0x054C ? d.getProductId() : 0;
        if (product == 0x0268 || named(d, "dualshock 3") || named(d, "playstation 3") || named(d, "playstation(r)3")) return PS3;
        return product == 0x05C4 || product == 0x05C5 || product == 0x09CC || product == 0x0BA0 || named(d, "dualshock") || named(d, "playstation 4") ? PS4 : SONY;
    }

    boolean sony() { return maker == SONY || maker == PS4 || maker == PS3; }

    static final int AUTOMATIC = 0, GAMES_OWN = 1;  // the setting "button_pictures"; then these rows of MARKS
    private static final int[] STYLES = {OTHER, SONY, NINTENDO};

    static int pictures(SharedPreferences p) { return Math.max(0, Math.min(p.getInt("button_pictures", AUTOMATIC), GAMES_OWN + STYLES.length)); }

    /** the buttons in the same places on another kind of controller */
    void showAs(int pictures) {
        final int style = STYLES[pictures - GAMES_OWN - 1];
        final String[] marks = new String[3];
        final int[] of = {map.code[JUMP], map.code[PIXL], map.code[map.code[FLIP] != 0 ? FLIP : FLIP_TOO]};
        for (int i = 0; i < 3; i++) {
            final int place = place(of[i]);
            final int code = place < 0 ? of[i] : FACE[place == SOUTH ? 0 : place == EAST ? 1 : place == WEST ? 2 : 3];
            marks[i] = "";
            for (int m = 0; m < MARKED.length; m++) if (MARKED[m] == code) marks[i] = MARKS[style][m];
        }
        Native.setButtonMarks(marks[0], marks[1], marks[2], style == OTHER ? 1 : style == SONY ? 2 : 0);
    }

    /** Has the game show this controller's buttons, or its own for one whose letters are not known. */
    void show() {
        if (known) Native.setButtonMarks(shortMark(map.code[JUMP]), shortMark(map.code[PIXL]), shortMark(map.code[map.code[FLIP] != 0 ? FLIP : FLIP_TOO]), maker == XBOX || maker == XBOX_360 ? 1 : sony() ? 2 : 0);
        else hide();
    }

    static void hide() { Native.setButtonMarks("", "", "", 0); }

    private static final int[] Z_RZ = {MotionEvent.AXIS_Z, MotionEvent.AXIS_RZ}, RX_RY = {MotionEvent.AXIS_RX, MotionEvent.AXIS_RY};

    private static boolean has(InputDevice d, int... axes) {
        for (int axis : axes) if (d.getMotionRange(axis) == null) return false;
        return true;
    }

    /**
     * The axes among these four that are its triggers, left and right; null: none. Android passes the axes on as Linux has them if it does not
     * know the controller: the triggers of Xbox controllers are Z and RZ then, those of PlayStation's, which
     * have no driver either if they get this far, RX and RY.
     */
    private static int[] rawTriggers(InputDevice d) {
        if (!has(d, Z_RZ) || !has(d, RX_RY) || has(d, MotionEvent.AXIS_LTRIGGER) || has(d, MotionEvent.AXIS_RTRIGGER) || has(d, MotionEvent.AXIS_BRAKE) || has(d, MotionEvent.AXIS_GAS)) return null;
        return madeBySony(d) ? RX_RY : Z_RZ;
    }

    /** the axes of its right stick, x and y; null: it has none */
    static int[] rightStick(InputDevice d) { return has(d, Z_RZ) && rawTriggers(d) != Z_RZ ? Z_RZ : has(d, RX_RY) ? RX_RY : null; }

    private void load(String s) {
        if (!map.load(s.substring(s.indexOf(':') + 1)) || s.startsWith(NOW)) return;
        final int[] m = map.code;
        if (m[OPTIONS] == KeyEvent.KEYCODE_BUTTON_SELECT && m[PLUS] == KeyEvent.KEYCODE_BUTTON_START) {
            m[OPTIONS] = map.usual[OPTIONS];
            m[PLUS] = map.usual[PLUS];
        }
        if (m[OPTIONS_TOO] == KeyEvent.KEYCODE_BUTTON_THUMBL) m[OPTIONS_TOO] = 0;
    }

    void save(SharedPreferences p) { p.edit().putString(SETTING + own, NOW + map.stored()).apply(); }

    void reset() { map.set(map.usual); }

    /** In the menus: the button that jumps, if it is the A or the B of the usual map, else its A. */
    int selecting() { return map.code[JUMP] == map.usual[PIXL] ? map.usual[PIXL] : map.usual[JUMP]; }

    /** The one for the Pixl, if it is one of the four on the right and does not select, else the other one of A and B. */
    int goingBack() {
        final int select = selecting();
        for (int code : FACE) if (code == map.code[PIXL] && code != select) return code;
        return select == map.usual[JUMP] ? map.usual[PIXL] : map.usual[JUMP];
    }

    /** the function of a button, -1: none */
    int function(int code) { return map.owner(code == KeyEvent.KEYCODE_BACK ? KeyEvent.KEYCODE_BUTTON_SELECT : code); }  // some controllers send BACK for View

    static int bits(int function) { return function < 0 || function >= BITS.length ? 0 : BITS[function]; }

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
        final int[] raw = rawTriggers(e.getDevice());  // from -1, let go, to 1; 0 until the first one is touched
        if (raw != null ? e.getAxisValue(raw[0]) > 0 : Math.max(e.getAxisValue(MotionEvent.AXIS_LTRIGGER), e.getAxisValue(MotionEvent.AXIS_BRAKE)) > PRESSED) l.add(KeyEvent.KEYCODE_BUTTON_L2);
        if (raw != null ? e.getAxisValue(raw[1]) > 0 : Math.max(e.getAxisValue(MotionEvent.AXIS_RTRIGGER), e.getAxisValue(MotionEvent.AXIS_GAS)) > PRESSED) l.add(KeyEvent.KEYCODE_BUTTON_R2);
        float x = e.getAxisValue(MotionEvent.AXIS_HAT_X), y = e.getAxisValue(MotionEvent.AXIS_HAT_Y);
        if (x < -PRESSED) l.add(KeyEvent.KEYCODE_DPAD_LEFT);
        if (x > PRESSED) l.add(KeyEvent.KEYCODE_DPAD_RIGHT);
        if (y < -PRESSED) l.add(KeyEvent.KEYCODE_DPAD_UP);
        if (y > PRESSED) l.add(KeyEvent.KEYCODE_DPAD_DOWN);
        return l;
    }

    // ---- the sticks

    static final int STICK_LEFT = 0, STICK_RIGHT = 2, STICK_STEP = 5, DEAD_MOST = 45, FULL_LEAST = 50;
    static final int[] USUAL_STICKS = {15, 100, 15, 100};

    private void loadSticks(String s) {
        final String[] f = s.split(",");
        if (f.length != 4) return;
        final int[] n = new int[4];
        try {
            for (int i = 0; i < 4; i++) {
                n[i] = Integer.parseInt(f[i].trim());
                if (i % 2 == 0 ? n[i] < 0 || n[i] > DEAD_MOST : n[i] < FULL_LEAST || n[i] > 100) return;
            }
        } catch (NumberFormatException e) {
            return;
        }
        System.arraycopy(n, 0, sticks, 0, 4);
    }

    void setStick(SharedPreferences p, int which, int percent) {
        sticks[which] = percent;
        p.edit().putString(STICKS + own, sticks[0] + "," + sticks[1] + "," + sticks[2] + "," + sticks[3]).apply();
    }

    boolean usualSticks() { return java.util.Arrays.equals(sticks, USUAL_STICKS); }

    /** left x, y, right x, y as they are pushed, y down */
    static float[] pushed(MotionEvent e) {
        final int[] right = rightStick(e.getDevice());
        return new float[] {e.getAxisValue(MotionEvent.AXIS_X), e.getAxisValue(MotionEvent.AXIS_Y), right == null ? 0 : e.getAxisValue(right[0]), right == null ? 0 : e.getAxisValue(right[1])};
    }

    /** what the game gets of a push of the stick at `stick`, for each part of it */
    float scale(float x, float y, int stick) {
        final float length = (float) Math.hypot(x, y), dead = sticks[stick] / 100f;
        return length <= dead ? 0 : Math.min(1, (length - dead) / (sticks[stick + 1] / 100f - dead)) / length;
    }

    // ---- names

    /** what each function is called */
    static String[] names(Context c) {
        final String[] n = java.util.Arrays.copyOf(c.getResources().getStringArray(R.array.pad_functions), FUNCTIONS);
        n[FLIP_TOO] = c.getString(R.string.pad_second, n[FLIP]);
        n[SHAKE_TOO] = c.getString(R.string.pad_second, n[SHAKE]);
        n[OPTIONS_TOO] = c.getString(R.string.pad_second, n[OPTIONS]);
        System.arraycopy(c.getResources().getStringArray(R.array.pad_point_ways), 0, n, POINT_UP, 4);
        n[SAVE_STATE] = c.getString(R.string.act_save_state);
        n[LOAD_STATE] = c.getString(R.string.act_load_state);
        n[MUTE] = c.getString(R.string.act_mute);
        n[FAST] = c.getString(R.string.act_fast);
        n[NEXT_CHARACTER] = c.getString(R.string.act_next_character);
        n[NEXT_PIXL] = c.getString(R.string.act_next_pixl);
        n[LEVEL_MAP] = c.getString(R.string.page_level_map);
        return n;
    }

    boolean stickPoints(int function) { return function == POINTER && map.code[POINTER] == 0 && rightStick; }

    private static final int[] MARKED = {KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BUTTON_X, KeyEvent.KEYCODE_BUTTON_Y,
            KeyEvent.KEYCODE_BUTTON_L1, KeyEvent.KEYCODE_BUTTON_R1, KeyEvent.KEYCODE_BUTTON_L2, KeyEvent.KEYCODE_BUTTON_R2, KeyEvent.KEYCODE_BUTTON_SELECT,
            KeyEvent.KEYCODE_BUTTON_START, KeyEvent.KEYCODE_BUTTON_THUMBL, KeyEvent.KEYCODE_BUTTON_THUMBR, KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_DOWN,
            KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DPAD_RIGHT, KeyEvent.KEYCODE_BUTTON_C, KeyEvent.KEYCODE_BUTTON_Z};
    private static final String[][] MARKS = {
            {"A", "B", "X", "Y", "LB", "RB", "LT", "RT", "Select", "Start", "L3", "R3", "\u2191", "\u2193", "\u2190", "\u2192", "C", "Z"},
            {"\u2715", "\u25CB", "\u25A1", "\u25B3", "L1", "R1", "L2", "R2", "Create", "Options", "L3", "R3", "\u2191", "\u2193", "\u2190", "\u2192", "C", "Z"},
            {"B", "A", "Y", "X", "L", "R", "ZL", "ZR", "\u2212", "+", "L3", "R3", "\u2191", "\u2193", "\u2190", "\u2192", "C", "Z"},
            {"A", "X", "B", "Y", "ZL", "Z", "L", "R", "", "Start", "", "", "\u2191", "\u2193", "\u2190", "\u2192", "C", "Z"},
            {"A", "B", "X", "Y", "L1", "R1", "L2", "R2", "Select", "Start", "L3", "R3", "\u2191", "\u2193", "\u2190", "\u2192", "C", "Z"}};
    // the small buttons of XBOX to PS3; the others have OTHER's or SONY's names
    private static final String[][] SMALL = {{"View", "Menu"}, {"Back", "Start"}, {"Share", "Options"}, {"Select", "Start"}};

    /** the usual name of the maker's button (nothing tells what is printed on it); "": none */
    String shortMark(int code) {
        if (code >= KeyEvent.KEYCODE_BUTTON_1 && code <= KeyEvent.KEYCODE_BUTTON_16) return String.valueOf(code - KeyEvent.KEYCODE_BUTTON_1 + 1);
        if (maker >= XBOX && code == KeyEvent.KEYCODE_BUTTON_SELECT) return SMALL[maker - XBOX][0];
        if (maker >= XBOX && code == KeyEvent.KEYCODE_BUTTON_START) return SMALL[maker - XBOX][1];
        for (int i = 0; i < MARKED.length; i++) if (MARKED[i] == code) return MARKS[maker < XBOX ? maker : sony() ? SONY : OTHER][i];
        return "";
    }

    /** as it stands in a sentence; without a controller the names of the usual makers. The menu's font has neither PlayStation's signs nor
     *  the minus sign and would give way to another one */
    String name(Context c, int code) {
        if (any) switch (code) {
            case KeyEvent.KEYCODE_BUTTON_A: return "A / " + c.getString(R.string.btn_cross);
            case KeyEvent.KEYCODE_BUTTON_B: return "B / " + c.getString(R.string.btn_circle);
            case KeyEvent.KEYCODE_BUTTON_X: return "X / " + c.getString(R.string.btn_square);
            case KeyEvent.KEYCODE_BUTTON_Y: return "Y / " + c.getString(R.string.btn_triangle);
            case KeyEvent.KEYCODE_BUTTON_L1: return "L1 / LB";
            case KeyEvent.KEYCODE_BUTTON_R1: return "R1 / RB";
            case KeyEvent.KEYCODE_BUTTON_L2: return "L2 / LT";
            case KeyEvent.KEYCODE_BUTTON_R2: return "R2 / RT";
            case KeyEvent.KEYCODE_BUTTON_SELECT: return "Select / View";
            case KeyEvent.KEYCODE_BUTTON_START: return "Start / Menu";
            default: break;
        }
        final String mark = shortMark(code);
        switch (mark) {
            case "": return code == 0 ? "\u2014" : KeyMap.words(code);
            case "\u2715": return c.getString(R.string.btn_cross);
            case "\u25CB": return c.getString(R.string.btn_circle);
            case "\u25A1": return c.getString(R.string.btn_square);
            case "\u25B3": return c.getString(R.string.btn_triangle);
            case "\u2212": return "\u2013";
            default: return mark;
        }
    }

    static final int SOUTH = 0, EAST = 1, NORTH = 2, WEST = 3;

    /** the place of a button on the right, -1: it is none of them */
    int place(int code) {
        final int[] places = letters ? new int[] {EAST, SOUTH, NORTH, WEST} : new int[] {SOUTH, EAST, WEST, NORTH};
        for (int i = 0; i < 4; i++) if (FACE[i] == code) return places[i];
        return -1;
    }

    /** the same with its place, for the four on the right */
    String placeName(Context c, int code) {
        final int[] places = {R.string.btn_bottom, R.string.btn_right, R.string.btn_top, R.string.btn_left};
        final int place = place(code);
        return place < 0 || wiiRemote ? name(c, code) : c.getString(places[place], name(c, code));
    }

    /** of the button that does it; the right stick where it does */
    String inUse(Context c, int function) { return mapTogether(function) ? "A + 2" : stickPoints(function) ? c.getString(R.string.pad_right_stick) : name(c, map.code[function]); }
}
