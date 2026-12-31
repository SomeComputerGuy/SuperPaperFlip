package io.github.somecomputerguy.superpaperflip;

import android.content.Context;
import android.graphics.Color;
import android.graphics.RectF;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.TextView;

import java.util.List;

/** A note over the game's picture, at its top or its bottom. */
final class Hint {
    private final int edge, size, margin;
    private View view;

    Hint(int edge) { this(edge, 24, 24); }

    /** in sp and dp */
    Hint(int edge, int size, int margin) {
        this.edge = edge;
        this.size = size;
        this.margin = margin;
    }

    /** to where the picture is now */
    void move(FrameLayout over) { if (view != null && over != null && view.getParent() != over) show(over, words); }

    private String words;

    boolean shown() { return view != null; }

    boolean pressed() { return view != null && view.isPressed(); }

    /** null: hidden */
    void show(FrameLayout over, String text) {
        hide();
        if (text == null || over == null) return;
        final Context c = over.getContext();
        view = line(c, text);
        words = text;
        final FrameLayout.LayoutParams at = new FrameLayout.LayoutParams(-2, -2, edge | Gravity.CENTER_HORIZONTAL);
        at.topMargin = at.bottomMargin = GameUi.px(c, margin);
        over.addView(view, at);
    }

    void hide() {
        if (view != null && view.getParent() != null) ((ViewGroup) view.getParent()).removeView(view);
        view = null;
    }

    private TextView line(Context c, String text) {
        TextView v = new TextView(c);
        v.setText(text);
        v.setTextColor(Color.WHITE);
        v.setTextSize(size);
        v.setGravity(Gravity.CENTER);
        v.setPadding(GameUi.px(c, 24), GameUi.px(c, 10), GameUi.px(c, 24), GameUi.px(c, 10));
        v.setBackground(GameUi.slot(c, 0xD0101820, 0));
        Lettering.on(v);
        return v;
    }

    /** a line to tap, where no button of the screen is; without such a place the buttons under it still get their presses */
    void show(FrameLayout over, String text, List<RectF> taken, Runnable tapped) {
        hide();
        if (over == null || over.getWidth() <= 0) return;
        Context c = over.getContext();
        TextView line = line(c, text);
        int w = over.getWidth(), h = over.getHeight(), space = GameUi.px(c, margin), any = View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED);
        int[] at = null;
        for (int smaller = 0; at == null && smaller <= 6; smaller += 3) {
            line.setTextSize(size - smaller);
            line.measure(View.MeasureSpec.makeMeasureSpec(Math.max(1, w - 2 * space), View.MeasureSpec.AT_MOST), any);
            int whole = line.getMeasuredWidth();
            for (float part : new float[] {1, 0.65f, 0.45f}) {
                line.measure(View.MeasureSpec.makeMeasureSpec(Math.round(whole * part), View.MeasureSpec.AT_MOST), any);
                at = place(w, h, line.getMeasuredWidth(), line.getMeasuredHeight(), space, taken);
                if (at != null) break;
            }
        }
        int wide = line.getMeasuredWidth(), high = line.getMeasuredHeight();
        FrameLayout.LayoutParams p = new FrameLayout.LayoutParams(wide, high, Gravity.TOP | Gravity.LEFT);
        p.leftMargin = at != null ? at[0] : (w - wide) / 2;
        p.topMargin = at != null ? at[1] : h - space - high;
        FrameLayout box = new FrameLayout(c) {
            @Override
            public boolean dispatchTouchEvent(MotionEvent e) {
                if (e.getActionMasked() == MotionEvent.ACTION_DOWN)
                    for (RectF r : taken) if (r.contains(getLeft() + e.getX(), getTop() + e.getY())) return false;
                return super.dispatchTouchEvent(e);
            }
        };
        box.addView(line, -1, -1);
        box.setOnClickListener(v -> tapped.run());
        box.setFocusable(false);
        over.addView(view = box, p);
    }

    /** {left, top} nearest to the middle of the lower edge, null: none */
    static int[] place(int w, int h, int wide, int high, int margin, List<RectF> taken) {
        int step = Math.max(1, margin / 4), side = (w - wide) / 2 - margin, far = Integer.MAX_VALUE;
        int[] best = null;
        for (int up = 0; up <= h - 2 * margin - high && up < far; up += step)
            for (int away = 0; away <= side && up + away < far; away += step)
                for (int left : new int[] {(w - wide) / 2 - away, (w - wide) / 2 + away}) {
                    int top = h - margin - high - up;
                    boolean free = up + away < far;
                    for (RectF r : taken) free &= r.right <= left || r.left >= left + wide || r.bottom <= top || r.top >= top + high;
                    if (!free) continue;
                    best = new int[] {left, top};
                    far = up + away;
                }
        return best;
    }
}
