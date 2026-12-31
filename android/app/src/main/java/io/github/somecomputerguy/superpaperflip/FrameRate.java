package io.github.somecomputerguy.superpaperflip;

/** Pictures a second: a number for what the game draws itself (NATIVE, ...) and with pictures calculated in between so many times the game's, by Lossless Scaling or, from BUILTIN on, by us. */
final class FrameRate {
    static final int NATIVE = 1000, NATIVE_120 = 2000, NATIVE_180 = 4000, NATIVE_240 = 5000, BUILTIN = 10;
    static final int[] DRAWN = {60};  // what the game can draw itself
    private static final int[] ALL = {NATIVE, NATIVE_120, NATIVE_180, NATIVE_240, NATIVE + BUILTIN + 2, NATIVE + BUILTIN + 3, NATIVE + BUILTIN + 4, NATIVE_120 + BUILTIN + 2, NATIVE + 2, NATIVE + 3, NATIVE + 4, NATIVE_120 + 2};

    private FrameRate() {}

    /** What the player can choose; display: all rates of the display at the resolution in use, Android switches between them. */
    static int[] values(boolean dll, float[] display) {
        int[] out = new int[ALL.length];
        int n = 0;
        for (int r : ALL)
            if (r == NATIVE || drawn(base(r)) && even(fps(r), display) && (dll || !lossless(r))) out[n++] = r;
        return java.util.Arrays.copyOf(out, n);
    }

    private static boolean drawn(int fps) {
        for (int d : DRAWN) if (d == fps) return true;
        return false;
    }

    /** whether every picture stands equally long */
    static boolean even(int fps, float[] display) {
        for (float hz : display) {
            final int n = Math.round(hz / fps);
            if (n > 0 && Math.abs(hz - n * fps) <= 0.02f * hz) return true;
        }
        return false;
    }

    /** The chosen rate, or the fastest one of its kind up to it that is possible now. */
    static int current(int drawn, int between, int[] values) {
        int best = NATIVE;
        for (int r : values)
            if (base(r) <= drawn && (between(r) == 0 || between(r) / BUILTIN == between / BUILTIN && between(r) <= between) && fps(r) > fps(best)) best = r;
        return best;
    }

    static int base(int rate) { return rate >= NATIVE_240 ? 240 : rate >= NATIVE_180 ? 180 : rate >= NATIVE_120 ? 120 : 60; }

    static int between(int rate) { return rate % NATIVE; }

    static int times(int rate) { return Math.max(between(rate) % BUILTIN, 1); }

    static int fps(int rate) { return base(rate) * times(rate); }

    static boolean lossless(int rate) { return between(rate) > 1 && between(rate) < BUILTIN; }

    static boolean builtin(int rate) { return between(rate) > BUILTIN; }

    static float fastest(float[] display) {
        float most = 0;
        for (float hz : display) most = Math.max(most, hz);
        return most;
    }
}
