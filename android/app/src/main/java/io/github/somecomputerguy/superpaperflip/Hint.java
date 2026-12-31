package io.github.somecomputerguy.superpaperflip;

import android.content.Context;
import android.graphics.Color;
import android.view.Gravity;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.TextView;

/** A note over the game's picture, at its top or its bottom. */
final class Hint {
    private final int edge, size, margin;
    private TextView view;

    Hint(int edge) { this(edge, 24, 24); }

    /** in sp and dp */
    Hint(int edge, int size, int margin) {
        this.edge = edge;
        this.size = size;
        this.margin = margin;
    }

    /** to where the picture is now */
    void move(FrameLayout over) { if (view != null && over != null && view.getParent() != over) show(over, view.getText().toString()); }

    boolean shown() { return view != null; }

    /** null: hidden */
    void show(FrameLayout over, String text) {
        hide();
        if (text == null || over == null) return;
        final Context c = over.getContext();
        view = new TextView(c);
        view.setText(text);
        view.setTextColor(Color.WHITE);
        view.setTextSize(size);
        view.setGravity(Gravity.CENTER);
        view.setPadding(GameUi.px(c, 24), GameUi.px(c, 10), GameUi.px(c, 24), GameUi.px(c, 10));
        view.setBackground(GameUi.slot(c, 0xD0101820, 0));
        Lettering.on(view);
        final FrameLayout.LayoutParams at = new FrameLayout.LayoutParams(-2, -2, edge | Gravity.CENTER_HORIZONTAL);
        at.topMargin = at.bottomMargin = GameUi.px(c, margin);
        over.addView(view, at);
    }

    void hide() {
        if (view != null && view.getParent() != null) ((ViewGroup) view.getParent()).removeView(view);
        view = null;
    }
}
