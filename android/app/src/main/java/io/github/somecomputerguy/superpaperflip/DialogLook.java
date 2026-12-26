package io.github.somecomputerguy.superpaperflip;

import java.util.HashSet;
import java.util.Set;

final class DialogLook {
    private DialogLook() {}

    static boolean inline(boolean content, int lines) { return !content && lines >= 1 && lines <= 2; }

    static Set<Integer> red(Set<Integer> cancels, Set<Integer> marked) {
        Set<Integer> red = new HashSet<>(marked);
        for (int i : marked) if (!cancels.contains(i)) return red;
        red.addAll(cancels);
        return red;
    }

    static float labelSize(float base, int room, float width, float least) {
        float floor = base * Math.min(1, least);
        return width <= 0 ? base : Math.max(floor, Math.min(base, base * Math.max(0, room) / width));
    }

    static int[] widths(float[] text, int[] pad, int room) {
        float sumText = 0;
        int sumPad = 0;
        for (int i = 0; i < text.length; i++) {
            sumText += text[i];
            sumPad += pad[i];
        }
        if (sumText <= 0 || room <= sumPad) return null;
        int[] w = new int[text.length];
        for (int i = 0; i < text.length; i++) w[i] = pad[i] + (int) (text[i] * (room - sumPad) / sumText);
        return w;
    }
}
