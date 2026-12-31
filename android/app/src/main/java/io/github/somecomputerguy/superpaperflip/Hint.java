package io.github.somecomputerguy.superpaperflip;

import android.content.Context;
import android.graphics.Color;
import android.view.Gravity;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.TextView;

/** One line over the game's picture, at its top or its bottom. */
final class Hint {
    private final int edge;
    private TextView view;

    Hint(int edge) { this.edge = edge; }

    boolean shown() { return view != null; }

    /** null: hidden */
    void show(FrameLayout over, String text) {
        hide();
        if (text == null || over == null) return;
        final Context c = over.getContext();
        view = new TextView(c);
        view.setText(text);
        view.setTextColor(Color.WHITE);
        view.setTextSize(24);
        view.setGravity(Gravity.CENTER);
        view.setPadding(GameUi.px(c, 24), GameUi.px(c, 10), GameUi.px(c, 24), GameUi.px(c, 10));
        view.setBackground(GameUi.slot(c, 0xD0101820, 0));
        Lettering.on(view);
        final FrameLayout.LayoutParams at = new FrameLayout.LayoutParams(-2, -2, edge | Gravity.CENTER_HORIZONTAL);
        at.topMargin = at.bottomMargin = GameUi.px(c, 24);
        over.addView(view, at);
    }

    void hide() {
        if (view != null && view.getParent() != null) ((ViewGroup) view.getParent()).removeView(view);
        view = null;
    }
}
