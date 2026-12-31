package io.github.somecomputerguy.superpaperflip;

import android.os.Build;

/** What suits a device whose player has not chosen it. The settings themselves stay empty, so a choice of the player always counts. */
final class Profiles {
    private Profiles() {}

    // As measured for the computer version (runtime/src/desktop/profiles.cpp), which has another graphics driver: the Pi 4's chip needs 9 ms for a
    // picture of 480 lines and 32 ms for one of 720, that of the Orange Pi 5 7 ms for one of 1440 and 16 ms for one of 2160.
    private static final int PI_4_LINES = 480, RK3588_LINES = 1440;

    private static final String CHIP = (Build.HARDWARE + " " + Build.BOARD + " " + Build.DEVICE + (Build.VERSION.SDK_INT >= 31 ? " " + Build.SOC_MODEL : "")).toLowerCase(java.util.Locale.ROOT);

    static final int NONE = 0, PI_4 = 1, RK3588 = 2;

    static int of(String chip) { return chip.contains("rpi4") || chip.contains("bcm2711") ? PI_4 : chip.contains("rk3588") ? RK3588 : NONE; }

    private static final int HERE = of(CHIP);

    /** the most lines that "Automatic" draws; 0: as many as the display has (TV boxes: MainActivity.automaticLines()) */
    static int lines() { return HERE == PI_4 ? PI_4_LINES : HERE == RK3588 ? RK3588_LINES : 0; }

    /** Redrawn pictures: the Pi 4's driver takes minutes to get ready for redrawing. */
    static boolean redrawn() { return HERE != PI_4; }
}
