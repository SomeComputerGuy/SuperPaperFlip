package io.github.somecomputerguy.superpaperflip;

import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;

/** "Find the best settings" (best_settings.h): measures, shows what was found and saves what the player accepts. */
final class BestSettings {
    private BestSettings() {}

    static final int IDLE = 0, RUNNING = 1, FOUND = 2, SAME = 3, LIGHTEST = 4, PROCESSOR = 5, LATER = 6, MEMORY = 8, OTHER = 9, EDGE = 10, HEAVIER = 11, STEP = 12;
    static final int KEEP = Integer.MIN_VALUE, FIRST = 4, EVERY = 250;

    private static final int STANDS_MS = 10000;  // until the game stands still: it may be writing its save

    /** Holds the game while it is there. The next dialog of a run is made before the last one lets go. */
    private static GameDialog dialog(MainActivity a) {
        GameDialog d = new GameDialog(a).title(R.string.opt_best);
        a.holdForDialog(true);
        d.setOnDismissListener(x -> a.holdForDialog(false));
        return d;
    }

    private static String rate() { return Native.frameRate() + " FPS"; }

    static void ask(MainActivity a, Runnable changed) {
        dialog(a).message(a.getString(R.string.best_ask, rate()))
                .button(R.string.opt_cancel, null).button(R.string.best_go, () -> start(a, changed)).primary().show();
    }

    /** the question over the game, asked by the hint */
    static void offer(MainActivity a) {
        dialog(a).message(a.getString(R.string.best_ask, rate())).button(R.string.opt_cancel, null)
                .button(R.string.slow_hint_never, () -> a.prefs.edit().putBoolean("slow_hint", false).apply())
                .button(R.string.best_go, () -> start(a, () -> {})).primary().show();
    }

    private static int label(String option) {
        switch (option) {
            case "res_lines": return R.string.opt_resolution;
            case "paper_shadows": return R.string.opt_paper_shadows;
            case "smaa": return R.string.opt_edge_smoothing;
            default: return R.string.opt_enlarging;
        }
    }

    private static String value(MainActivity a, String option, int v) {
        switch (option) {
            case "res_lines": return a.linesName(v);
            case "paper_shadows": return a.getString(v == 0 ? R.string.opt_off : v == 1 ? R.string.look_light : R.string.look_strong);
            case "smaa": return v == 0 ? a.getString(R.string.opt_off) : "SMAA";
            default: return v == 0 ? a.getString(R.string.opt_enlarging_usual) : "FSR 1";
        }
    }

    private static void use(MainActivity a, String option, int v) {
        if (option.equals("res_lines")) {
            a.setLines(v);
            return;
        }
        a.prefs.edit().putInt(option, v).apply();
        Native.setOption(option, v);
    }

    private static String running(MainActivity a, int[] r) { return r[2] == 0 ? a.getString(R.string.best_starting) : a.getString(R.string.best_running, r[1], r[2]); }

    private static void start(MainActivity a, Runnable changed) {
        String[] options = Native.bestOptions();
        int[] now = new int[options.length];
        for (int i = 0; i < now.length; i++) now[i] = options[i].equals("res_lines") ? a.lines() : a.prefs.getInt(options[i], 0);
        GameDialog[] stopping = {null};
        Runnable stop = () -> {
            Native.bestStop();
            stopping[0] = dialog(a).message(R.string.compile_stopping).cancelable(false);
            stopping[0].show();
        };
        GameDialog d = dialog(a).message(R.string.best_starting)
                .button(R.string.work_stop, stop).destructive();
        d.setOnCancelListener(x -> stop.run());
        d.show();
        d.getWindow().getDecorView().setKeepScreenOn(true);
        Handler h = new Handler(Looper.getMainLooper());
        final long until = SystemClock.uptimeMillis() + STANDS_MS;
        h.postDelayed(new Runnable() {
            private boolean begun;

            @Override
            public void run() {
                if (a.isFinishing() || a.isDestroyed()) {
                    Native.bestStop();
                    return;
                }
                if (!begun && stopping[0] == null) {
                    begun = Native.bestStart(now);
                    if (!begun && SystemClock.uptimeMillis() >= until) {
                        d.dismiss();
                        tell(a, a.getString(R.string.best_failed));
                        return;
                    }
                }
                int[] r = begun ? Native.bestReport() : new int[] {stopping[0] == null ? RUNNING : IDLE, 0, 0};
                if (r[0] == RUNNING) {
                    if (stopping[0] == null) d.setMessage(running(a, r));
                    h.postDelayed(this, EVERY);
                    return;
                }
                if (stopping[0] != null) {
                    stopping[0].dismiss();
                    if (!a.inFront()) a.menuForReturn();
                    return;
                }
                d.dismiss();
                if (r[0] == IDLE) a.menuForReturn();
                show(a, options, now, r, changed);
            }
        }, EVERY);
    }

    private static void tell(MainActivity a, String words) { dialog(a).message(words).button(R.string.opt_ok, null).show(); }

    private static void show(MainActivity a, String[] options, int[] now, int[] r, Runnable changed) {
        if (r[0] == IDLE) return;
        String rate = rate(), leftOut = r[3] != 0 ? "\n\n" + a.getString(R.string.best_left_out) : "";
        boolean any = false;
        for (int i = FIRST; i < r.length; i++) any |= r[i] != KEEP;
        if (!any || r[0] != FOUND && r[0] != LIGHTEST && r[0] != STEP) {
            tell(a, r[0] == LIGHTEST ? a.getString(R.string.best_lightest_same, rate) : r[0] == SAME ? a.getString(R.string.best_same, rate) + leftOut : r[0] == PROCESSOR ? a.getString(R.string.best_processor, rate) : r[0] == OTHER ? a.getString(R.string.best_other, rate)
                    : r[0] == EDGE ? a.getString(R.string.best_edge, rate) : r[0] == HEAVIER ? a.getString(R.string.best_heavier, rate)
                    : a.getString(r[0] == LATER ? R.string.best_later : r[0] == MEMORY ? R.string.best_memory : R.string.best_failed));
            return;
        }
        StringBuilder words = new StringBuilder(a.getString(r[0] == FOUND ? R.string.best_found : r[0] == STEP ? R.string.best_step : R.string.best_lightest, rate)).append('\n');
        for (int i = 0; i < options.length; i++)
            if (r[FIRST + i] != KEEP)
                words.append('\n').append(a.getString(R.string.best_line, a.getString(label(options[i])), value(a, options[i], r[FIRST + i]), value(a, options[i], now[i])));
        words.append(leftOut);
        Runnable take = () -> {
            for (int i = 0; i < options.length; i++) if (r[FIRST + i] != KEEP) use(a, options[i], r[FIRST + i]);
            changed.run();
        };
        GameDialog d = dialog(a).message(words);
        if (r[0] != LIGHTEST) d.button(R.string.best_keep, null).button(R.string.best_use, take).primary().show();
        else d.button(R.string.best_use, take).button(R.string.best_keep, null).primary().show();
    }
}
