package io.github.somecomputerguy.superpaperflip;

import android.content.SharedPreferences;

/** When the buttons on the touch screen are shown. */
final class OnscreenControls {
    static final int ALWAYS = 0, UNTIL_TOUCHED = 1, NEVER = 2;
    static final int[] SIZES = {70, 80, 90, 100, 110};  // in percent; larger ones would lie on each other
    static final int SIZE_DEFAULT = 3;

    private OnscreenControls() {}

    static int mode(SharedPreferences p, boolean tv) { return MenuRules.pick(p.getInt("onscreen_mode", -1), NEVER + 1, tv ? NEVER : UNTIL_TOUCHED); }

    static int size(SharedPreferences p) { return MenuRules.pick(p.getInt("onscreen_size", SIZE_DEFAULT), SIZES.length, SIZE_DEFAULT); }
}
