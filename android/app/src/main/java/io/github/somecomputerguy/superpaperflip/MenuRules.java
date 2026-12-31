package io.github.somecomputerguy.superpaperflip;

/** What the options menu decides without a screen. */
final class MenuRules {
    private MenuRules() {}

    static int step(int idx, int n, int dir, boolean wrap) {
        int to = idx + dir;
        return wrap ? (to + n) % n : Math.max(0, Math.min(n - 1, to));
    }

    static final long LATE_MS = 1000;

    /** What was pressed while the menu could not answer is forgotten: the time up to which that is so. */
    static long unanswered(long pressed, long now, long before) { return now - pressed > LATE_MS ? now : before; }

    static int pick(int v, int n, int fallback) { return v >= 0 && v < n ? v : fallback; }

    static final int[] LINES = {0, 480, 720, 1080, 1440, 2160};  // the console's own are 480; 0: as many as the screen has

    /** The entries of LINES to offer: up to the second one that fills the picture, and the saved one. */
    static int[] resolutions(int pictureLines, int saved) {
        int[] out = new int[LINES.length];
        int n = 0, above = 0;
        for (int i = 0; i < LINES.length; i++) {
            if (LINES[i] != 0 && above == 2 && LINES[i] != saved) continue;
            out[n++] = i;
            if (LINES[i] != 0 && above < 2 && LINES[i] >= pictureLines) above++;
        }
        return java.util.Arrays.copyOf(out, n);
    }

    /** pictures of the game a second that a display with these rates can show; 180 only where each picture stands equally long */
    static int[] rates(float[] display) {
        float most = 0;
        for (float hz : display) most = Math.max(most, hz);
        int[] out = new int[4];
        int n = 0;
        for (int fps : new int[] {60, 120, 180, 240})
            if (fps == 60 || (fps == 180 ? even(fps, display) : fps <= most * 1.1f)) out[n++] = fps;
        return java.util.Arrays.copyOf(out, n);
    }

    static boolean even(int fps, float[] display) {
        for (float hz : display) {
            final int n = Math.round(hz / fps);
            if (n > 0 && Math.abs(hz - n * fps) <= 0.02f * hz) return true;
        }
        return false;
    }

    /** the place of the most of these rates up to the wanted one */
    static int rateIndex(int[] rates, int wanted) {
        int best = 0;
        for (int i = 0; i < rates.length; i++) if (rates[i] <= wanted) best = i;
        return best;
    }

    static int firstFocus(boolean[] focusable, boolean[] destructive) { return focusFrom(focusable, destructive, 0); }

    static int focusFrom(boolean[] focusable, boolean[] destructive, int from) {
        for (int i = Math.max(0, from); i < focusable.length; i++) if (focusable[i] && !destructive[i]) return i;
        return from > 0 ? focusFrom(focusable, destructive, 0) : -1;
    }

    /** The size of the tabs' letters, so that all of them fit whichever is chosen. */
    static float tabCell(float[] widths, float avail, float margin, float max, float chosenText, float chosenPlate) {
        float cell = max;
        for (int sel = 0; sel < widths.length; sel++) {
            float sum = 0, margins = 0;
            for (int i = 0; i < widths.length; i++) {
                sum += widths[i] * (i == sel ? chosenText * chosenPlate : 1);
                margins += 2 * margin * (i == sel ? chosenPlate : 1);
            }
            if (sum > 0) cell = Math.min(cell, (avail - margins) / sum);
        }
        return cell;
    }

    static final int UI_FPS = 30, OPEN_FRAMES = 30, CLOSE_FRAMES = 28, TAB_FRAMES = 24;

    static long frames(int n) { return n * 1000L / UI_FPS; }

    static float ease(float t) {
        t = Math.max(0, Math.min(1, t));
        return t * t * (3 - 2 * t);
    }

    static final float PAGE_HALF = 360, EDGE = 12;

    static float[] pageArea(float w, float h, float unit, float cutTop, float cutBottom) {
        return new float[] {Math.max(h / 2 - PAGE_HALF * unit, cutTop + EDGE * unit), Math.min(h / 2 + PAGE_HALF * unit, h - cutBottom - EDGE * unit)};
    }

    static final int ROW_SUBMENU = 0, ROW_TITLE = 1, ROW_VALUE = 2;
    static final int PAD_NONE = 0, PAD_OPEN = 1, PAD_BACK = 2, PAD_DEC = 3, PAD_INC = 4;

    static int padKey(int row, int dx) {
        if (row == ROW_SUBMENU) return dx > 0 ? PAD_OPEN : PAD_NONE;
        if (row == ROW_TITLE) return dx < 0 ? PAD_BACK : PAD_NONE;
        return dx < 0 ? PAD_DEC : dx > 0 ? PAD_INC : PAD_NONE;
    }

    static final int BOOST_MAX = 15, VOLUME_STEP = 5;

    static int boost(int stored) { return Math.max(0, Math.min(BOOST_MAX, stored)); }

    static float boostGain(int stored) { return (float) Math.pow(10, boost(stored) / 20.0); }

    static int volume(int stored) { return Math.max(0, Math.min(100, stored)); }

    /** as audio::set_volume() */
    static float volumeGain(int stored) {
        float part = volume(stored) / 100f;
        return part * part;
    }

    static int volumeAt(float part) { return volume(Math.round(part * 100 / VOLUME_STEP) * VOLUME_STEP); }

    static int side(java.util.Random r) { return r.nextBoolean() ? 1 : -1; }

    /** The place of the button that opens the menu, {left, top, right, bottom}: below the picture `pic` (x, y, width, height),
     *  else at the bottom beside it, else on it. */
    static float[] button(float w, float h, float[] pic, float size, float min, float wide) {
        float gap = Math.max(1f, size * 0.15f), bar = h - pic[1] - pic[3], bh = Math.min(size, bar - 2 * gap);
        if (bh >= min) return around(w / 2, h - bar / 2, Math.min(bh * wide, w - 2 * gap), bh);
        float side = w - pic[0] - pic[2], bw = Math.min(size * wide, side - 2 * gap);
        bh = bw / wide;
        if (bh >= min) return around(w - side / 2, h - gap - bh / 2, bw, bh);
        return around(w / 2, h - gap - size / 2, size * wide, size);
    }

    private static float[] around(float x, float y, float w, float h) { return new float[] {x - w / 2, y - h / 2, x + w / 2, y + h / 2}; }
}
