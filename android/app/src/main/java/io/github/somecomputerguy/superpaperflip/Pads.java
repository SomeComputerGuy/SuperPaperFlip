package io.github.somecomputerguy.superpaperflip;

import android.content.Context;
import android.content.SharedPreferences;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;

import java.util.ArrayDeque;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.function.IntConsumer;

/** The controllers, the keyboard and the mouse: their buttons and keys go to the game as InputMapper and KeyMap say, and the sticks. */
final class Pads {
    private static final int NOBODY = -1;
    private static final float STICK_USED = 0.5f, STICK_LET_GO = 0.4f;

    private static final class Pad {
        InputMapper map;
        boolean oneStick;
        final Map<Integer, Integer> keys = new HashMap<>();  // the buttons held and what they do; a change of `map` does not let go of them
        Set<Integer> axes = new HashSet<>();  // what is done by triggers and a hat: the same button may come as a key, as an axis or as both
        Set<Integer> held = new HashSet<>();
        Set<Integer> heard = new HashSet<>();  // the shortcuts that are held, in the game or in a menu
        final float[] pushed = new float[4];
        final boolean[] stickUsed = new boolean[2];  // until it is let go
        final Together together = new Together();
        List<Integer> analog = List.of();
        boolean optionsAxis, optionsKey;  // the button for the options is held as an axis, as a key, in the game or in a menu
    }

    private final Map<Integer, Pad> pads = new HashMap<>();
    private KeyMap keys;
    private final Map<Integer, Integer> keysHeld = new HashMap<>();  // and what they do
    private boolean keysUsed;  // after the controller used last
    private boolean onMap, touching;
    private final Set<Integer> mapKeys = new HashSet<>();
    private InputDevice keysOf;  // the keyboard or the remote used last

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

    /** IDLE: a button that Android would take for one of the two, or for a key that presses what is selected, and that must not do anything. */
    enum InMenu { SELECTS, GOES_BACK, IDLE, NONE }

    /** What a button does in the app's pages, dialogs and options: one selects, another one goes back. */
    static InMenu inMenu(InputDevice d, int code) {
        final MainActivity a = MainActivity.instance;
        if (a == null || !KeyEvent.isGamepadButton(code)) return InMenu.NONE;
        final InputMapper m = new InputMapper(a.prefs, d);
        if (code == m.selecting()) return InMenu.SELECTS;
        if (code == m.goingBack()) return InMenu.GOES_BACK;
        return switch (code) {
            case KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BUTTON_C, KeyEvent.KEYCODE_BUTTON_X, KeyEvent.KEYCODE_BUTTON_Y, KeyEvent.KEYCODE_BUTTON_Z,
                    KeyEvent.KEYCODE_BUTTON_THUMBL, KeyEvent.KEYCODE_BUTTON_THUMBR -> InMenu.IDLE;
            default -> InMenu.NONE;
        };
    }

    /** These two on a page, as Android's own keys; null: nothing happens (going back would leave the app). */
    static KeyEvent pageKey(KeyEvent e, boolean back) {
        final InMenu does = inMenu(e.getDevice(), e.getKeyCode());
        if (does == InMenu.NONE) return e;
        final boolean select = does == InMenu.SELECTS;
        if (!select && !(back && does == InMenu.GOES_BACK)) return null;
        return new KeyEvent(e.getDownTime(), e.getEventTime(), e.getAction(), select ? KeyEvent.KEYCODE_DPAD_CENTER : KeyEvent.KEYCODE_BACK,
                e.getRepeatCount(), e.getMetaState(), e.getDeviceId(), e.getScanCode(), e.getFlags(), e.getSource());
    }

    private final SharedPreferences prefs;
    private final Runnable options;
    private final IntConsumer shortcut;
    private final Runnable changed, played;
    private int last = NOBODY;  // the controller used last

    /** `options` hears when the button for them is pressed, `shortcut` which of the app's own functions, `changed`
     *  that another controller, or the keyboard, is used or does other things, `played` that the player has pushed a stick or
     *  pressed a button that is an axis, in the game */
    Pads(SharedPreferences prefs, Runnable options, IntConsumer shortcut, Runnable changed, Runnable played) {
        this.prefs = prefs;
        this.options = options;
        this.shortcut = shortcut;
        this.changed = changed;
        this.played = played;
        keys = new KeyMap(prefs);
    }

    private Pad pad(int device) {
        final Pad p = pads.computeIfAbsent(device, k -> new Pad());
        if (p.map == null) {
            final InputDevice d = InputDevice.getDevice(device);
            p.map = new InputMapper(prefs, d);
            p.oneStick = d != null && InputMapper.rightStick(d) == null;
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

    KeyMap keys() { return keys; }

    /** the controller that the player uses now, null: the keyboard, or there is none */
    InputDevice inUse() { return keysUsed || last == NOBODY ? null : device(); }

    /** what does it on the controller or the keyboard that is in use, as it stands in a sentence; "": nothing */
    String inUse(Context c, int function) {
        final InputMapper m = map();
        if (device() != null && !keysUsed) return m.map.code[function] == 0 && !m.stickPoints(function) && !m.mapTogether(function) ? "" : m.inUse(c, function);
        final int key = keys.map.code[function];
        return key == 0 || (remote(keysOf) && !keysOf.hasKeys(key)[0]) ? "" : KeyMap.name(c, key);
    }

    /** the same for the options; Esc of a keyboard, Back of a remote */
    String optionsInUse(Context c) {
        if (device() == null || keysUsed) return remote(keysOf) ? c.getString(R.string.opt_back) : "Esc";
        final String name = inUse(c, InputMapper.OPTIONS);
        return !name.isEmpty() ? name : inUse(c, InputMapper.OPTIONS_TOO);
    }

    /** it has keys, but not those of a keyboard */
    private static boolean remote(InputDevice d) { return d != null && d.getKeyboardType() == InputDevice.KEYBOARD_TYPE_NON_ALPHABETIC; }

    /** the keyboard or the mouse is used, not a controller */
    boolean keysUsed() { return keysUsed; }

    /** the settings were changed */
    void changed() {
        for (Pad p : pads.values()) p.map = null;
        keys = new KeyMap(prefs);
        show();
    }

    /** the game's texts show the buttons of device(); its own while the keyboard is used */
    void show() {
        marks();
        changed.run();
    }

    void touching(boolean now) {
        if (touching == now) return;
        touching = now;
        marks();
    }

    private void marks() {
        final int pictures = InputMapper.pictures(prefs);
        if (pictures > InputMapper.GAMES_OWN) map().showAs(pictures);
        else if (pictures != InputMapper.GAMES_OWN && touching) Native.setButtonMarks("A", "B", "X", 0);
        else if (pictures == InputMapper.GAMES_OWN || device() == null || keysUsed) InputMapper.hide();
        else map().show();
    }

    private void used(int device) {
        if (device == last && !keysUsed) return;
        last = device;
        keysUsed = false;
        show();
    }

    private void usedKeys(InputDevice d) {
        if (keysUsed && remote(d) == remote(keysOf)) return;
        keysUsed = true;
        keysOf = d;
        show();
    }

    private static boolean opensOptions(int function) { return function == InputMapper.OPTIONS || function == InputMapper.OPTIONS_TOO; }

    private static boolean ofTheApp(int function) { return function >= InputMapper.SAVE_STATE && function <= InputMapper.MUTE || function == InputMapper.NEXT_CHARACTER || function == InputMapper.NEXT_PIXL || function == InputMapper.LEVEL_MAP; }

    /** Is it the button or key for the options, and was it pressed just now? It opens them and closes them. A trigger comes as a key and
     *  as an axis, one after the other when it is pulled slowly: that is one press. Hears every key, in the game and in the menus. */
    boolean optionsPressed(KeyEvent e) {
        final boolean first = e.getAction() == KeyEvent.ACTION_DOWN && e.getRepeatCount() == 0;
        if (!isPad(e.getDevice())) return first && e.getKeyCode() == KeyEvent.KEYCODE_ESCAPE;
        final Pad p = pad(e.getDeviceId());
        if (!opensOptions(p.map.function(e.getKeyCode()))) return false;
        p.optionsKey = e.getAction() == KeyEvent.ACTION_DOWN;
        return first && !p.optionsAxis;
    }

    /** the same for its axes */
    private static boolean optionsPressed(Pad p, MotionEvent e) {
        final boolean before = p.optionsAxis;
        p.optionsAxis = false;
        for (int code : InputMapper.analogButtons(e)) p.optionsAxis |= opensOptions(p.map.function(code));
        return p.optionsAxis && !before && !p.optionsKey;
    }

    private static Set<Integer> functions(Pad p, MotionEvent e) {
        final Set<Integer> all = new HashSet<>();
        for (int code : InputMapper.analogButtons(e)) all.add(p.map.function(code));
        return all;
    }

    /** the shortcuts that were pressed just now */
    private void hear(Pad p, boolean act) {
        final Set<Integer> now = new HashSet<>(p.axes);
        now.addAll(p.keys.values());
        now.removeIf(f -> !ofTheApp(f));
        if (act) for (int f : now) if (!p.heard.contains(f) && !(onMap && forMap(p, f))) shortcut.accept(f);
        p.heard = now;
    }

    private static boolean forMap(Pad p, int function) {
        final int code = p.map.map.code[function];
        return function != InputMapper.LEVEL_MAP && (code == KeyEvent.KEYCODE_BUTTON_L2 || code == KeyEvent.KEYCODE_BUTTON_R2) || p.map.onMap(code) != 0;
    }

    void onMap(boolean on) {
        onMap = on;
        mapKeys.clear();
    }

    String[] mapMarks(Context c) { return touching ? new String[] {"", "", "", "", "", "", "", ""} : device() != null && !keysUsed ? map().mapMarks(c) : keys.mapMarks(); }

    int onMap(float[] push) {
        int does = 0;
        float x = 0, y = 0, zoom = 0;
        for (Pad p : pads.values()) {
            if (p.map == null) continue;
            final Set<Integer> held = new HashSet<>(p.keys.keySet());
            held.addAll(p.analog);
            for (int code : held) does |= p.map.onMap(code);
            x += p.pushed[0];
            y += p.pushed[1];
            zoom -= p.pushed[3];
            final int own = p.map.map.code[InputMapper.LEVEL_MAP];
            if (held.contains(KeyEvent.KEYCODE_BUTTON_R2) && own != KeyEvent.KEYCODE_BUTTON_R2) zoom++;
            if (held.contains(KeyEvent.KEYCODE_BUTTON_L2) && own != KeyEvent.KEYCODE_BUTTON_L2) zoom--;
        }
        for (int code : mapKeys) does |= keys.onMap(code);
        x += ((does & KeyMap.MOVE_RIGHT) != 0 ? 1 : 0) - ((does & KeyMap.MOVE_LEFT) != 0 ? 1 : 0);
        y += ((does & KeyMap.MOVE_DOWN) != 0 ? 1 : 0) - ((does & KeyMap.MOVE_UP) != 0 ? 1 : 0);
        zoom += ((does & KeyMap.CLOSER) != 0 ? 1 : 0) - ((does & KeyMap.FARTHER) != 0 ? 1 : 0);
        final float far = Math.max(1, (float) Math.hypot(x, y));
        push[0] = x / far;
        push[1] = y / far;
        push[2] = Math.max(-1, Math.min(1, zoom));
        return does & 255;
    }

    private boolean mapKey(int code, boolean down, boolean first, InputDevice from) {
        if (!onMap || keys.onMap(code) == 0) return false;
        if (!down) return mapKeys.remove(code);
        if (first) mapKeys.add(code);
        usedKeys(from);
        return true;
    }

    /** true if it was a button of a controller or a key that does something */
    boolean key(KeyEvent e) {
        final int code = e.getKeyCode();
        final boolean down = e.getAction() == KeyEvent.ACTION_DOWN;
        if (!down && e.getAction() != KeyEvent.ACTION_UP) return false;
        if (!isPad(e.getDevice())) {
            if (mapKey(code, down, e.getRepeatCount() == 0, e.getDevice())) return true;
            if (code != KeyEvent.KEYCODE_ESCAPE) return keyboard(code, down, e.getRepeatCount() == 0, e.getDevice());
            if (optionsPressed(e)) options.run();
            return true;
        }
        if (!InputMapper.assignable(code)) return false;
        final Pad p = pad(e.getDeviceId());
        used(e.getDeviceId());
        if (p.map.together(code)) together(p, e);
        else button(p, code, down, e.getRepeatCount() == 0);
        if (optionsPressed(e)) options.run();
        return true;
    }

    private void button(Pad p, int code, boolean down, boolean first) {
        if (!down) p.keys.remove(code);
        else if (first) p.keys.put(code, p.map.function(code));
        send();
        hear(p, true);
    }

    private void together(Pad p, KeyEvent e) {
        final int code = e.getKeyCode(), late = p.map.late(), device = e.getDeviceId();
        final boolean down = e.getAction() == KeyEvent.ACTION_DOWN;
        if (down && e.getRepeatCount() > 0) return;
        switch (code == late ? p.together.late(down, e.getEventTime()) : p.together.other(down, e.getEventTime())) {
            case PASSES -> button(p, code, down, true);
            case WAITS -> handler.postAtTime(() -> {
                final Boolean then = pads.get(device) == p ? p.together.next(SystemClock.uptimeMillis()) : null;
                if (then != null) button(pad(device), late, then, true);
            }, e.getEventTime() + Together.WITHIN);
            case BOTH -> {
                p.keys.remove(code == late ? KeyEvent.KEYCODE_BUTTON_B + KeyEvent.KEYCODE_BUTTON_2 - late : code);
                send();
                hear(p, true);
                shortcut.accept(InputMapper.LEVEL_MAP);
            }
            case ENDS -> { }
        }
    }

    private boolean keyboard(int code, boolean down, boolean first, InputDevice from) {
        final int function = keys.function(code);
        if (!down) {
            if (keysHeld.remove(code) == null) return false;
        } else {
            if (function < 0) return false;
            if (!first || keysHeld.putIfAbsent(code, function) != null) return true;
            usedKeys(from);
        }
        send();
        if (down && ofTheApp(function)) shortcut.accept(function);
        return true;
    }

    /** its left button points at the picture, which TouchView sees to */
    void mousePoints() {
        if (keysUsed) return;
        keysUsed = true;
        show();
    }

    // notches of the wheel still to be pressed, the first one is being pressed
    private final ArrayDeque<Integer> wheel = new ArrayDeque<>();
    private static final int NOTCHES = 3;
    private static final long NOTCH_MS = 50;
    private final Handler handler = new Handler(Looper.getMainLooper());

    /** true if it was a button or the wheel of the mouse that does something */
    boolean mouse(MotionEvent e) {
        final int notch = KeyMap.wheel(e), button = KeyMap.mouseButton(e);
        if (onMap && (notch != 0 || e.getActionMasked() != MotionEvent.ACTION_BUTTON_RELEASE)) return false;
        if (notch == 0) return button != 0 && keyboard(button, e.getActionMasked() == MotionEvent.ACTION_BUTTON_PRESS, true, null);
        if (keys.function(notch) < 0) return false;
        if (wheel.size() < NOTCHES) {
            wheel.add(notch);
            if (wheel.size() == 1) pressNotch();
        }
        return true;
    }

    private void pressNotch() {
        if (wheel.isEmpty()) return;
        final int notch = wheel.peek();
        keyboard(notch, true, true, null);
        handler.postDelayed(() -> {
            keyboard(notch, false, true, null);
            handler.postDelayed(() -> {
                wheel.poll();
                pressNotch();
            }, NOTCH_MS);
        }, NOTCH_MS);
    }

    /** a stick was pushed: once, when it passes half way */
    private static boolean stickUsed(Pad p, float[] pushed) {
        boolean now = false;
        for (int i = 0; i < 2; i++) {
            final boolean on = Math.hypot(pushed[2 * i], pushed[2 * i + 1]) > (p.stickUsed[i] ? STICK_LET_GO : STICK_USED);
            now |= on && !p.stickUsed[i];
            p.stickUsed[i] = on;
        }
        return now;
    }

    /** true if a stick or a trigger was moved */
    boolean motion(MotionEvent e) {
        if (!isPad(e.getDevice()) || e.getAction() != MotionEvent.ACTION_MOVE) return false;
        final Pad p = pad(e.getDeviceId());
        final float[] pushed = InputMapper.pushed(e);
        for (int i = 0; i < 4; i++) p.pushed[i] = pushed[i] * p.map.scale(pushed[i & 2], pushed[(i & 2) + 1], i & 2);
        final Set<Integer> before = p.axes;
        p.analog = InputMapper.analogButtons(e);
        p.axes = functions(p, e);
        p.held.retainAll(p.axes);
        p.axes.removeAll(p.held);
        if (stickUsed(p, pushed) || !before.containsAll(p.axes)) {
            used(e.getDeviceId());
            played.run();
        }
        send();
        hear(p, true);
        if (optionsPressed(p, e)) options.run();
        return true;
    }

    /**
     * It was moved in a menu: a trigger that is still held when the menu closes was not pressed in the game.
     * true: a trigger that opens the options was pressed.
     */
    boolean movedInMenu(MotionEvent e) {
        if (!isPad(e.getDevice()) || e.getAction() != MotionEvent.ACTION_MOVE) return false;
        final Pad p = pad(e.getDeviceId());
        p.analog = InputMapper.analogButtons(e);
        p.held = functions(p, e);
        p.heard = new HashSet<>(p.held);
        return optionsPressed(p, e);
    }

    /** It is used in a menu: the options show its buttons from now on. true: they showed another one's. */
    boolean usedInMenu(InputDevice d) {
        if (!isPad(d) || (d.getId() == last && !keysUsed)) return false;
        used(d.getId());
        return true;
    }

    boolean stickUsedInMenu(MotionEvent e) {
        return isPad(e.getDevice()) && e.getAction() == MotionEvent.ACTION_MOVE && stickUsed(pad(e.getDeviceId()), InputMapper.pushed(e)) && usedInMenu(e.getDevice());
    }

    /** true: it was the one in use */
    boolean gone(int device) {
        final boolean used = device == last && !keysUsed;
        if (pads.remove(device) != null) send();
        if (device == last) last = NOBODY;
        show();
        return used;
    }

    /** nothing is held any more: the app does not hear of it while it is behind others */
    void release() {
        pads.replaceAll((device, p) -> {
            final Pad now = new Pad();
            now.optionsAxis = p.optionsAxis;
            now.optionsKey = p.optionsKey;
            now.heard = p.heard;
            now.held.addAll(p.axes);
            now.held.addAll(p.held);
            return now;
        });
        keysHeld.clear();
        mapKeys.clear();
        send();
    }

    private void send() {
        final Set<Integer> does = new HashSet<>(keysHeld.values());
        boolean oneStick = false;
        final float[] sticks = new float[4];
        for (Pad p : pads.values()) {
            final Set<Integer> held = new HashSet<>(p.axes);
            held.addAll(p.keys.values());
            oneStick |= p.oneStick && held.contains(InputMapper.POINTER);
            does.addAll(held);
            for (int i = 0; i < 4; i += 2) further(sticks, i, p.pushed[i], p.pushed[i + 1]);
        }
        final float x = way(does, InputMapper.POINT_LEFT, InputMapper.POINT_RIGHT), y = way(does, InputMapper.POINT_UP, InputMapper.POINT_DOWN);
        if (x != 0 || y != 0) further(sticks, 2, x / (float) Math.hypot(x, y), y / (float) Math.hypot(x, y));
        int buttons = 0;
        for (int f : does) buttons |= InputMapper.bits(f);
        Native.setPad(buttons, sticks[0], sticks[1], sticks[2], sticks[3], oneStick, keysHeld.containsValue(InputMapper.POINTER));
    }

    private static float way(Set<Integer> does, int minus, int plus) { return (does.contains(plus) ? 1 : 0) - (does.contains(minus) ? 1 : 0); }

    private static void further(float[] sticks, int i, float x, float y) {
        if (Math.hypot(x, y) <= Math.hypot(sticks[i], sticks[i + 1])) return;
        sticks[i] = x;
        sticks[i + 1] = y;
    }
}
