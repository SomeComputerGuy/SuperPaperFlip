package io.github.somecomputerguy.superpaperflip;

import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

final class PerfLine {
    static final int FPS = 1, FRAME = 2, CPU = 4, GPU = 8, TEMP_CPU = 16, TEMP_GPU = 32, TEMP_BAT = 64, SETTINGS = 128, BATTERY = 256, POWER = 512, USUAL = 255;
    static final String SEP = " · ";

    private PerfLine() {}

    private static boolean ok(float v) { return !Float.isNaN(v) && v >= 0; }

    private static String f(String fmt, float v) { return String.format(Locale.ROOT, fmt, v); }

    private static String part(String name, float load, boolean showLoad, float temp, boolean showTemp) {
        StringBuilder b = new StringBuilder(name);
        if (showLoad && ok(load)) b.append(' ').append(f("%.0f", load)).append('%');
        if (showTemp && ok(temp)) b.append(' ').append(f("%.0f", temp)).append("°C");
        return b.length() == name.length() ? name + " –" : b.toString();
    }

    static String text(int items, float fps, float avgFps, float shownFps, float frameMs, float frameMaxMs, String res,
                       float cpu, float gpu, float cpuTemp, float gpuTemp, float batTemp, float batPercent, float batWatts, List<String> settings) {
        List<String> s = new ArrayList<>();
        if ((items & FPS) != 0) {
            String n = ok(fps) ? f("%.0f", fps) : "–", shown = ok(shownFps) ? f("%.0f", shownFps) : n;
            if (ok(fps) && !shown.equals(n)) n += "→" + shown;
            s.add(n + " fps" + (ok(avgFps) ? " avg " + f("%.1f", avgFps) : ""));
        }
        if ((items & FRAME) != 0)
            s.add((ok(frameMs) ? f("%.1f", frameMs) : "–") + " ms" + (ok(frameMaxMs) ? " max " + f("%.1f", frameMaxMs) : ""));
        if ((items & (FRAME | SETTINGS)) != 0) s.add(res);
        if ((items & (CPU | TEMP_CPU)) != 0) s.add(part("CPU", cpu, (items & CPU) != 0, cpuTemp, (items & TEMP_CPU) != 0));
        if ((items & (GPU | TEMP_GPU)) != 0) {
            s.add(part("GPU", gpu, (items & GPU) != 0, gpuTemp, (items & TEMP_GPU) != 0));
        }
        if ((items & (BATTERY | POWER | TEMP_BAT)) != 0) {
            String b = (items & POWER) != 0 && ok(batWatts) ? " " + f("%.1f", batWatts) + " W" : "";
            if ((items & TEMP_BAT) != 0 || ((items & BATTERY) != 0 && ok(batPercent)) || !b.isEmpty()) {
                String p = part("Bat", batPercent, (items & BATTERY) != 0, batTemp, (items & TEMP_BAT) != 0);
                s.add(b.isEmpty() ? p : p.endsWith(" –") ? "Bat" + b : p + b);
            }
        }
        if ((items & SETTINGS) != 0 && settings != null) s.addAll(settings);
        return String.join(SEP, s);
    }

    interface Measure { float of(String s); }

    /** The line, broken between its parts where it is wider than `room`; what is left after `most` rows stays in the last one. */
    static List<String> rows(String line, Measure m, float room, int most) {
        List<String> rows = new ArrayList<>();
        for (String part : line.split(SEP)) {
            int last = rows.size() - 1;
            String longer = last < 0 ? part : rows.get(last) + SEP + part;
            if (last < 0 || (rows.size() < most && m.of(longer) > room)) rows.add(part);
            else rows.set(last, longer);
        }
        return rows;
    }

    static float textSize(float w, float h) { return Math.min(w, h) / 40f; }

    static float fitSize(float size, float textW, float room) {
        return Math.max(size * 0.6f, Math.min(size, size * room * 0.97f / (textW + size)));
    }
}
