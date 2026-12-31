package io.github.somecomputerguy.superpaperflip;

import android.graphics.Color;
import android.view.Gravity;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;

/** Over this device's screen while everything is on the TV: dark, and a touch says for a while how to use the device again. */
final class DarkCover extends FrameLayout {
    private static final long SHOWN_MS = 5000;

    private final MainActivity activity;
    private final LinearLayout way;
    private final Runnable hide = () -> tell(false);

    DarkCover(MainActivity a) {
        super(a);
        activity = a;
        setBackgroundColor(Color.BLACK);
        setVisibility(GONE);
        way = new LinearLayout(a);
        way.setOrientation(LinearLayout.VERTICAL);
        way.setGravity(Gravity.CENTER);
        way.addView(text(R.string.dark_text));
        final TextView back = text(R.string.dark_use);
        final int p = GameUi.px(a, 24);
        back.setPadding(p, p / 2, p, p / 2);
        back.setBackground(GameUi.slot(a, 0xFF303030, 0));
        back.setOnClickListener(v -> activity.setTvRole(Displays.IN_HAND));
        final LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-2, -2);
        lp.topMargin = p;
        way.addView(back, lp);
        addView(way, new LayoutParams(-2, -2, Gravity.CENTER));
        Lettering.on(this);
        setOnClickListener(v -> tell(way.getVisibility() != VISIBLE));
    }

    private TextView text(int words) {
        final TextView t = new TextView(getContext());
        t.setText(words);
        t.setTextColor(0xFFB0B0B0);
        t.setTextSize(20);
        t.setGravity(Gravity.CENTER);
        return t;
    }

    void cover(boolean on) {
        if (on == (getVisibility() == VISIBLE)) return;
        setVisibility(on ? VISIBLE : GONE);
        tell(on);
    }

    private void tell(boolean on) {
        way.setVisibility(on ? VISIBLE : INVISIBLE);
        removeCallbacks(hide);
        if (on) postDelayed(hide, SHOWN_MS);
        activity.brightness(getVisibility() == VISIBLE && !on ? WindowManager.LayoutParams.BRIGHTNESS_OVERRIDE_OFF : WindowManager.LayoutParams.BRIGHTNESS_OVERRIDE_NONE);
    }
}
