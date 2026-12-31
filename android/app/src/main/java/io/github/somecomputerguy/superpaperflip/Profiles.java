package io.github.somecomputerguy.superpaperflip;

import android.os.Build;

import java.util.Locale;

/** What suits a device whose player has not chosen it. The settings themselves stay empty, so a choice of the player always counts. */
final class Profiles {
    private Profiles() {}

    static final int NONE = 0, PI_4 = 1, RK3588 = 2, THOR = 3, PIXEL = 4, PIXEL_PRO = 5;

    static int of(String manufacturer, String model, String chip) {
        if (chip.contains("rpi4") || chip.contains("bcm2711")) return PI_4;
        if (chip.contains("rk3588")) return RK3588;
        if (model == null) return NONE;
        if ("AYN".equalsIgnoreCase(manufacturer)) return model.toLowerCase(Locale.ROOT).contains("thor") ? THOR : NONE;
        if (!"Google".equalsIgnoreCase(manufacturer)) return NONE;
        return model.matches("Pixel 1[01] Pro( XL| Fold)?") ? PIXEL_PRO : model.matches("Pixel 1[01]") ? PIXEL : NONE;
    }

    private static final int HERE = of(Build.MANUFACTURER, Build.MODEL,
            (Build.HARDWARE + " " + Build.BOARD + " " + Build.DEVICE + (Build.VERSION.SDK_INT >= 31 ? " " + Build.SOC_MODEL : "")).toLowerCase(Locale.ROOT));

    /** the most lines that "Automatic" draws; 0: as many as the display has (on a TV: MainActivity.automaticLines()) */
    static int lines() {
        switch (HERE) {
            // Measured with the computer version (runtime/src/desktop/profiles.cpp), which has another graphics driver: the Pi 4 needs 9 ms for a
            // picture of 480 lines and 32 ms for one of 720, the Orange Pi 5 7 ms for one of 1440 and 16 ms for one of 2160.
            case PI_4: return 480;
            case RK3588: return 1440;
            // Not measured with this game: what these hold in Paint Splash. Their own screens have no more, it is for a TV.
            case THOR: case PIXEL: return 1080;
            case PIXEL_PRO: return 1440;
            default: return 0;
        }
    }

    /** Redrawn pictures: the Pi 4's driver takes minutes to get ready for redrawing. */
    static boolean redrawn() { return HERE != PI_4; }
}
