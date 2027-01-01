package io.github.somecomputerguy.superpaperflip;

import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.util.Log;
import android.view.Display;

import java.io.File;
import java.io.FileNotFoundException;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;

/** The frame rate, and Lossless Scaling's frame generation with the shaders of the player's own Lossless.dll, a copy of which lies in the app's storage. */
final class Lossless {
    static final int PICK = 10;
    static final int[] FLOWS = {25, 50, 75, 100};
    private static final long LARGEST = 64L << 20;

    private final MainActivity a;
    private Runnable filled;
    private long stamp = -1;
    private boolean tested;

    Lossless(MainActivity a) { this.a = a; }

    /** the text for a reason that the native side names, or take() */
    static int why(String name) {
        switch (String.valueOf(name)) {
            case "why_chip": return R.string.why_chip;
            case "why_no_memory": return R.string.why_no_memory;
            case "why_not_written": return R.string.why_not_written;
            case "why_dll": return R.string.why_dll;
            default: return R.string.why_file;
        }
    }

    static File dll(Context c) { return new File(new File(c.getFilesDir(), "lsfg"), "Lossless.dll"); }

    boolean there() { return dll(a).isFile(); }

    boolean tested() {
        final File f = dll(a);
        final long now = f.lastModified() * 31 + f.length();
        if (now != stamp) {
            tested = Native.frameGenDllTested(f.getAbsolutePath());
            stamp = now;
        }
        return tested;
    }

    /** Mali GPUs can hang with it: there it runs only after the player accepted that, each time it is switched on. */
    private boolean allowed() { return !Native.frameGenRiskyGpu() || a.prefs.getBoolean("fg_risk_ok", false); }

    // ---- the frame rate

    /** all rates at which a display can show as many points as now */
    private static float[] rates(Display on) {
        final Display.Mode now = on.getMode(), all[] = on.getSupportedModes();
        final float[] hz = new float[all.length + 1];
        hz[all.length] = now.getRefreshRate();
        for (int i = 0; i < all.length; i++)
            if (all[i].getPhysicalWidth() == now.getPhysicalWidth() && all[i].getPhysicalHeight() == now.getPhysicalHeight()) hz[i] = all[i].getRefreshRate();
        return hz;
    }

    float[] display() { return rates(a.pictureDisplay()); }

    private int[] values(float[] display) { return FrameRate.values(there(), Native.moreThan60Possible(), display); }

    /** for a window with the picture: the slowest mode of the display that shows all pictures evenly, else the slowest one that is fast enough; 0: Android chooses */
    int mode(Display on) {
        final int fps = FrameRate.fps(rate(values(rates(on))));
        if (fps <= 60) return 0;
        final Display.Mode now = on.getMode();
        Display.Mode best = null;
        boolean even = false;
        for (Display.Mode m : on.getSupportedModes()) {
            if (m.getPhysicalWidth() != now.getPhysicalWidth() || m.getPhysicalHeight() != now.getPhysicalHeight()) continue;
            final boolean its = FrameRate.even(fps, new float[] {m.getRefreshRate()});
            if (!its && (even || m.getRefreshRate() < fps - 1)) continue;
            if (best != null && its == even && m.getRefreshRate() >= best.getRefreshRate()) continue;
            best = m;
            even = its;
        }
        return best == null ? 0 : best.getModeId();
    }

    static void ask(android.view.Window w, int mode) {
        final android.view.WindowManager.LayoutParams p = w.getAttributes();
        if (p.preferredDisplayModeId == mode) return;
        p.preferredDisplayModeId = mode;
        w.setAttributes(p);
    }

    int[] rates() { return values(display()); }

    int rate() { return rate(rates()); }

    int rate(int[] rates) {
        final int drawn = SafeStart.used("frame_rate", a.prefs.getInt("frame_rate", 60)), between = SafeStart.used("between", a.prefs.getInt("between", 0));
        return FrameRate.current(drawn, between < FrameRate.BUILTIN && !allowed() ? 0 : between, rates);
    }

    /** `after` runs when it is decided */
    void choose(int rate, Runnable after) {
        if (!FrameRate.lossless(rate) || allowed()) {
            set(rate);
            after.run();
            return;
        }
        new GameDialog(a).title(R.string.fg_risk_title).message(a.getString(R.string.fg_risk_text, Native.gpuName())).cancelable(false)
                .button(R.string.fg_risk_keep_off, after)
                .button(R.string.fg_risk_accept, () -> {
                    a.prefs.edit().putBoolean("fg_risk_ok", true).apply();
                    set(rate);
                    after.run();
                }).show();
    }

    private void set(int rate) {
        final android.content.SharedPreferences.Editor e = a.prefs.edit().putInt("frame_rate", FrameRate.base(rate)).putInt("between", FrameRate.between(rate));
        if (!FrameRate.lossless(rate)) e.remove("fg_risk_ok");  // it is asked again the next time
        e.apply();
        apply();
    }

    /** Another display may not show what was chosen. The running game takes it on with its next picture. */
    void apply() {
        final float[] display = display();
        final int rate = rate(values(display));
        Native.setOption("frame_rate", FrameRate.base(rate));
        Native.setOption("display_hz", Math.round(FrameRate.fastest(display)));
        Native.setFrameGenRiskAccepted(a.prefs.getBoolean("fg_risk_ok", false));
        Native.applyFrameGen(FrameRate.lossless(rate), dll(a).getAbsolutePath(), a.prefs.getBoolean("fg_quality", false), flow() / 100f, FrameRate.times(rate), a.prefs.getBoolean("fg_ui_detection", true));
        Native.setBetween(FrameRate.builtin(rate) ? FrameRate.times(rate) : 0);
        a.applyDisplayMode();
    }

    static String name(Context c, int rate) {
        return c.getString(FrameRate.lossless(rate) ? R.string.fps_lossless : FrameRate.builtin(rate) ? R.string.fps_builtin : R.string.fps_native, FrameRate.fps(rate), FrameRate.times(rate), FrameRate.base(rate));
    }

    /** the same, and whether it does not work here */
    String shownName(int rate) {
        final String name = name(a, rate);
        return FrameRate.builtin(rate) && rate == rate() && !Native.betweenError().isEmpty() ? name + " (" + a.getString(R.string.fg_not_working) + ")" : name;
    }

    // ---- Lossless Scaling's own settings

    int flow() { return FLOWS[MenuRules.at(FLOWS, a.prefs.getInt("fg_flow", 50))]; }

    /** beside the name of its page */
    String state() {
        if (!there()) return "";
        final int rate = rate();
        return !FrameRate.lossless(rate) ? a.getString(R.string.opt_off) : !Native.frameGenError().isEmpty() ? a.getString(R.string.fg_not_working) : "×" + FrameRate.times(rate);
    }

    // ---- the player's copy of the DLL

    void pick(Runnable then) {
        filled = then;
        if (a.hasPicker())
            try {
                a.startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), PICK);
                return;
            } catch (ActivityNotFoundException e) {
                Log.w("superpaperflip", "no file chooser: " + e);
            }
        a.pickFile(R.string.opt_fg_choose_dll, new String[] {".dll"}, f -> take(Uri.fromFile(f)));
    }

    void take(Uri file) {
        final File to = dll(a), part = new File(to.getParentFile(), "Lossless.dll.new");
        a.withProgress(R.string.folder_copying, () -> {
            String problem = "why_file";
            to.getParentFile().mkdirs();
            try (InputStream in = a.getContentResolver().openInputStream(file); OutputStream out = new FileOutputStream(part)) {
                if (in == null) throw new FileNotFoundException("no data");
                final byte[] some = new byte[1 << 16];
                long size = 0;
                while (size <= LARGEST) {
                    problem = "why_file";
                    final int n = in.read(some);
                    problem = "why_not_written";
                    if (n <= 0) break;
                    out.write(some, 0, n);
                    size += n;
                }
                out.flush();
                problem = size > LARGEST ? "why_dll" : Native.checkFrameGenDll(part.getAbsolutePath());
            } catch (IOException | SecurityException e) {
                Log.w("superpaperflip", "Lossless.dll", e);
            }
            if (problem == null) Native.applyFrameGen(false, "", false, 1, 2, true);  // it has read the one from before
            if (problem == null && !part.renameTo(to)) problem = "why_not_written";
            if (problem != null) part.delete();
            return problem == null ? "" : problem;
        }, (now, problem) -> now.lossless.taken(problem));
    }

    private void taken(String problem) {
        if (problem == null || !problem.isEmpty()) {
            apply();  // the one from before goes on
            say(a.getString(R.string.fg_bad_dll, a.getString(why(problem))));
            return;
        }
        final int[] rates = rates();
        int now = rate(rates);
        for (int r : rates) if (!FrameRate.lossless(now) && FrameRate.lossless(r)) now = r;
        if (!FrameRate.lossless(now)) {
            done();
            return;
        }
        choose(now, () -> {
            if (FrameRate.lossless(rate())) say(a.getString(tested() ? R.string.fg_dll_ok : R.string.fg_dll_untested));
            else done();
        });
    }

    private void say(String words) {
        done();
        new GameDialog(a).title(R.string.fg_title).message(words).button(R.string.opt_ok, null).show();
    }

    private void done() { if (filled != null) filled.run(); }

    void remove() {
        final File f = dll(a);
        if (f.exists() && !f.delete()) Log.w("superpaperflip", "Lossless.dll not deleted");
        if (a.prefs.getInt("between", 0) < FrameRate.BUILTIN) a.prefs.edit().putInt("between", 0).remove("fg_risk_ok").apply();
        apply();
    }
}
