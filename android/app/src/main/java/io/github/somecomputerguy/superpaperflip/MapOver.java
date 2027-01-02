package io.github.somecomputerguy.superpaperflip;

import android.graphics.Color;
import android.view.View;
import android.widget.FrameLayout;

final class MapOver extends FrameLayout {
    private static final float LONGEST = 0.1f, GROUND = 0.9f;

    private final MainActivity activity;
    private final Pads pads;
    private final LevelPage own;
    private final float[] look = new float[Native.OVER_LOOK], push = new float[3];
    private LevelPage page;
    private boolean open;

    MapOver(MainActivity activity, Pads pads) {
        super(activity);
        this.activity = activity;
        this.pads = pads;
        own = new LevelPage(activity, activity, true);
        own.setVisibility(INVISIBLE);
        own.setAlpha(0);
        addView(own);
        addView(new PageMotion.Pacer(activity) {
            private float last = PageMotion.seconds();

            @Override
            void move() {
                final float now = PageMotion.seconds();
                MapOver.this.move(Math.min(now - last, LONGEST));
                last = now;
            }
        });
    }

    private void move(float seconds) {
        final boolean is = Native.mapOpen();
        if (is != open) turn(is);
        if (open && place() != page) {
            if (page == own) leave();
            page = place();
            own.setVisibility(page == own ? VISIBLE : INVISIBLE);
            own.setEnabled(page == own);
        }
        if (open) {
            Native.handPage(true, pads.mapMarks(activity));
            final int does = pads.onMap(push);
            page.act(Native.steerPage(does, push[0], push[1], push[2], seconds));
        }
        if (page == own) {
            Native.overPage(open, seconds, look);
            setBackgroundColor(Color.argb(Math.round(255 * GROUND * look[Native.GROUND]), 0, 0, 0));
            own.setAlpha(look[Native.OVER_PAGE]);
            if (look[Native.GROUND] > 0) own.show(seconds);
        }
        if (!open && !Native.mapAsked() && !(page == own && look[Native.GROUND] > 0)) activity.mapGone(this);
    }

    private LevelPage place() {
        final LevelPage below = activity.levelPageBelow();
        return below != null ? below : own;
    }

    private void leave() {
        Native.overPage(false, 1, look);
        setBackgroundColor(Color.TRANSPARENT);
    }

    private void turn(boolean on) {
        open = on;
        if (on) {
            if (page == own && place() != own) leave();
            page = place();
        }
        own.setVisibility(page == own ? VISIBLE : INVISIBLE);
        own.setEnabled(on && page == own);
        pads.onMap(on);
        if (!on) Native.handPage(false, new String[0]);
    }

    void end() {
        Native.askMap(false);
        if (open) turn(false);
        if (page == own) leave();
    }
}
