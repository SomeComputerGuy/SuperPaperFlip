package io.github.somecomputerguy.superpaperflip;

import android.content.Intent;

import java.util.Map;

/** Safe mode: one start with the plain game. The player's settings stay as they are, but these are not used. */
final class SafeStart {
    private SafeStart() {}

    static final String ENTRY = "io.github.somecomputerguy.superpaperflip.SafeMode";
    static boolean on;

    private static final Map<String, Integer> PLAIN = Map.of("lines", 480, "tv_aspect", 0, "vsync", 0, "redrawn", 0, "auto_state", 0, "leave_state", 0);
    static final String[] SWITCHES = {"skip_fade", "intro_skip", "instant_text", "one_is_no", "hold_again", "cheats", "cheat_hp", "cheat_hits", "cheat_flip", "cheat_strike",
            "cheat_keep", "cheat_coins", "cheat_shop", "cheat_moon", "cheat_status", "cheat_clock", "cheat_tokens", "cheat_heal", "cheat_light", "cheat_stylish", "cheat_pit_key",
            "cheat_missed", "hard", "no_warning", "hud_away", "free_walk", "other_enemies", "health_bars", "sound_texts"};
    static final String[] NUMBERS = {"cheat_pickup", "cheat_xp", "cheat_speed"};

    /** The entry is not in the list of apps; from the recent apps the game starts as usual. */
    static boolean asked(Intent i) {
        return i != null && i.getComponent() != null && ENTRY.equals(i.getComponent().getClassName()) && (i.getFlags() & Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY) == 0;
    }

    static int used(String name, int own) { return !on ? own : java.util.Arrays.asList(SWITCHES).contains(name) ? 0 : PLAIN.getOrDefault(name, own); }

    static void option(String name, int own) { Native.setOption(name, used(name, own)); }
}
