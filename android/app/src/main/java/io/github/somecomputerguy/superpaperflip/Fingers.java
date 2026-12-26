package io.github.somecomputerguy.superpaperflip;

import android.content.Context;
import android.view.View;

/** Android ignores every further finger while the first one rests where nothing takes it (the hand that holds the
 *  phone, on the edge of the display). A view below all others takes it. */
final class Fingers {
    private Fingers() {}

    static View rest(Context c) {
        View v = new View(c);
        v.setOnTouchListener((x, e) -> true);
        return v;
    }
}
