package io.github.somecomputerguy.superpaperflip;

import android.content.Context;
import android.os.Build;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.os.VibratorManager;
import android.view.InputDevice;

/** The Remote's motor on the controller in use, or on this device while playing by touch or with a controller without one. */
final class Rumble {
    static final int WEAK = 0, NORMAL = 1, STRONG = 2;
    private static final long LONGEST_MS = 10000, TEST_MS = 2000, CONFIRM_MS = 150;

    private final Context context;
    private InputDevice controller;  // in use, or null (touch)
    private int amplitude = VibrationEffect.DEFAULT_AMPLITUDE;
    private Vibrator runs;           // for the game
    boolean enabled = true;

    Rumble(Context c) { context = c; }

    void strength(int which) { amplitude = which == WEAK ? 90 : which == STRONG ? 255 : VibrationEffect.DEFAULT_AMPLITUDE; }

    /** the motor in use can run weaker and stronger */
    boolean adjustable() {
        final Vibrator v = vibrator();
        return v != null && v.hasAmplitudeControl();
    }

    /** The controller that rumbles now (null: this device). */
    void setController(InputDevice d) {
        if (d == null ? controller == null : controller != null && d.getId() == controller.getId()) return;
        stop();
        controller = d;
    }

    /** the game's motor goes on or off */
    void run(boolean on) {
        if (!on) stop();
        else if (enabled && runs == null) runs = buzz(LONGEST_MS);
    }

    void stop() {
        if (runs != null) runs.cancel();
        runs = null;
    }

    /** a button on the screen was touched; what the game sends to the same motor goes first */
    void tap() {
        final Vibrator v = runs != null ? null : deviceVibrator(context);
        if (v != null) v.vibrate(VibrationEffect.createPredefined(VibrationEffect.EFFECT_CLICK));
    }

    boolean canVibrate() { return vibrator() != null; }

    /** this device itself has a motor, whatever the controller has */
    boolean deviceVibrates() { return deviceVibrator(context) != null; }

    void test() { buzz(TEST_MS); }

    void confirm() { buzz(CONFIRM_MS); }

    private Vibrator buzz(long ms) {
        final Vibrator v = vibrator();
        if (v != null) v.vibrate(VibrationEffect.createOneShot(ms, amplitude));
        return v;
    }

    private Vibrator vibrator() {
        if (controller != null) {
            final Vibrator v = Build.VERSION.SDK_INT >= Build.VERSION_CODES.S ? controller.getVibratorManager().getDefaultVibrator() : controller.getVibrator();
            if (v != null && v.hasVibrator()) return v;
        }
        return deviceVibrator(context);
    }

    /** this device's motor, or null */
    private static Vibrator deviceVibrator(Context c) {
        final Vibrator v;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            final VibratorManager m = c.getSystemService(VibratorManager.class);
            v = m != null ? m.getDefaultVibrator() : null;
        } else v = c.getSystemService(Vibrator.class);
        return v != null && v.hasVibrator() ? v : null;
    }
}
