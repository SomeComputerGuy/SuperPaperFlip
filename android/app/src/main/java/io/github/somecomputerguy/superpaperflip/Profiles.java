package io.github.somecomputerguy.superpaperflip;

import android.os.Build;

import java.util.Locale;

/** What suits a device whose player has not chosen it. The settings themselves stay empty, so a choice of the player always counts. */
final class Profiles {
    private Profiles() {}

    static final int NONE = 0, PI_4 = 1, RK3588 = 2, SHIELD = 3;

    static int of(String chip) {
        return chip.contains("rpi4") || chip.contains("bcm2711") ? PI_4 : chip.contains("rk3588") ? RK3588 : chip.contains("mdarcy") ? SHIELD : NONE;  // the NVIDIA Shield TV Pro of 2019; the older ones are slower
    }

    private static final int HERE = of((Build.HARDWARE + " " + Build.BOARD + " " + Build.DEVICE + (Build.VERSION.SDK_INT >= 31 ? " " + Build.SOC_MODEL : "")).toLowerCase(Locale.ROOT));

    /** the most lines that "Automatic" draws; 0: as many as the display has (on a TV: MainActivity.automaticLines()) */
    static int lines() {
        switch (HERE) {
            // Measured with the computer version (runtime/src/desktop/profiles.cpp), which has another graphics driver: the Pi 4 needs 9 ms for a
            // picture of 480 lines and 32 ms for one of 720, the Orange Pi 5 7 ms for one of 1440 and 16 ms for one of 2160.
            case PI_4: return 480;
            case RK3588: return 1440;
            case SHIELD: return 2160;  // measured: 8 to 13 ms for a picture, in the town and in rooms of six chapters
            default: return 0;
        }
    }

    /** Redrawn pictures: the Pi 4's driver takes minutes to get ready for redrawing. */
    static boolean redrawn() { return HERE != PI_4; }
}
