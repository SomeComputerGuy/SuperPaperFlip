package io.github.somecomputerguy.superpaperflip;

import android.content.Context;
import android.graphics.Typeface;
import android.view.View;
import android.view.ViewGroup;
import android.widget.TextView;
import java.io.File;

/** The game's own lettering for the pages and dialogs, once a disc was opened (runtime/src/art/lettering.h). */
final class Lettering {
    private static final String MORE = "\u2013\u2014\u2018\u2019\u201A\u201C\u201D\u201E\u2026\u202F";  // what it has besides Latin letters
    private static final float LEAST_SP = 14;  // small print stays as it is

    private static Typeface face;

    private Lettering() {}

    static boolean ready(Context c) {
        if (face != null) return true;
        File file = new File(c.getCacheDir(), "shaders/pages/lettering.ttf");
        if (file.exists()) face = new Typeface.Builder(file).build();
        return face != null;
    }

    static Typeface face() { return face; }

    private static boolean covers(CharSequence s) {
        for (int i = 0; i < s.length(); i++)
            if (s.charAt(i) >= 0x100 && MORE.indexOf(s.charAt(i)) < 0) return false;
        return true;
    }

    /** For all texts in there that it has the letters for, but not for small print. */
    static void on(View v) { on(v, LEAST_SP * v.getResources().getDisplayMetrics().scaledDensity); }

    /** The same, whatever the size of the text. */
    static void onAll(View v) { on(v, 0); }

    private static void on(View v, float least) {
        if (!ready(v.getContext())) return;
        if (v instanceof ViewGroup) {
            ViewGroup g = (ViewGroup) v;
            for (int i = 0; i < g.getChildCount(); i++) on(g.getChildAt(i), least);
        } else if (v instanceof TextView) {
            TextView t = (TextView) v;
            if (t.getTextSize() < least || !covers(t.getText())) return;
            Typeface was = t.getTypeface();
            t.setTypeface(face, was == null ? Typeface.NORMAL : was.getStyle());
        }
    }
}
