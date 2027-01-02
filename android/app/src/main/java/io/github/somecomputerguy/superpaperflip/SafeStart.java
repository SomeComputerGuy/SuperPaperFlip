package io.github.somecomputerguy.superpaperflip;

import static java.util.Map.entry;

import android.content.Intent;

import java.util.Map;

/** Safe mode: one start with the plain game. The player's settings stay as they are, but these are not used. */
final class SafeStart {
    private SafeStart() {}

    static final String ENTRY = "io.github.somecomputerguy.superpaperflip.SafeMode";
    static boolean on;

    private static final Map<String, Integer> PLAIN = Map.ofEntries(entry("lines", 480), entry("tv_aspect", 0), entry("frame_rate", 60), entry("between", 0), entry("vsync", 0), entry("redrawn", 0), entry("auto_state", 0), entry("leave_state", 0), entry("level_page", 0), entry("level_map", 0), entry("both_below", 0),
            entry("smaa", 0), entry("fsr", 0), entry("paper_shadows", 0), entry("old_tv", 0), entry("sharpening", 0), entry("saturation", 100), entry("brightness", 100), entry("contrast", 100), entry("gamma", 100), entry("colours_apart", 0));
    static final String[] SWITCHES = {"dyn_res", "page_boss_hp", "skip_fade", "intro_skip", "instant_text", "one_is_no", "talk_on", "hold_again", "cheats", "cheat_hp", "cheat_hits", "cheat_flip", "cheat_strike",
            "cheat_keep", "cheat_coins", "cheat_shop", "cheat_moon", "cheat_status", "cheat_clock", "cheat_tokens", "cheat_heal", "cheat_light", "cheat_stylish", "cheat_pit_key",
            "cheat_missed", "hard", "no_warning", "hud_away", "free_walk", "other_enemies", "health_bars", "sound_texts"};
    static final String[] NUMBERS = {"cheat_pickup", "cheat_xp", "cheat_speed", "smaa", "fsr", "paper_shadows", "old_tv", "sharpening", "saturation", "brightness", "contrast", "gamma", "colours_apart", "page_spoilers", "page_filters"};

    /** The entry is not in the list of apps; from the recent apps the game starts as usual. */
    static boolean asked(Intent i) {
        return i != null && i.getComponent() != null && ENTRY.equals(i.getComponent().getClassName()) && (i.getFlags() & Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY) == 0;
    }

    static int used(String name, int own) { return !on ? own : java.util.Arrays.asList(SWITCHES).contains(name) ? 0 : PLAIN.getOrDefault(name, own); }

    /** The looks of the picture go back to their start, which is the plain picture, also in the game that this process begins. */
    static void resetLooks(android.content.SharedPreferences.Editor e) {
        for (String name : NUMBERS) {
            if (!PLAIN.containsKey(name)) continue;
            e.remove(name);
            Native.setOption(name, PLAIN.get(name));
        }
    }

    static void option(String name, int own) { Native.setOption(name, used(name, own)); }
}
