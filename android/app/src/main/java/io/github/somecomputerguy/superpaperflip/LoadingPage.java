package io.github.somecomputerguy.superpaperflip;

import android.view.View;
import android.widget.TextView;

/** Over the game until its first picture. */
final class LoadingPage {
    static final int LEAVE_MS = 250, ALONE_MS = 10000, DONE = 10000;

    final View view;
    private final TextView detail;
    private final ArtProgressBar bar;
    private final java.text.NumberFormat percent;

    LoadingPage(View view, TextView detail, ArtProgressBar bar) {
        this.view = view;
        this.detail = detail;
        this.bar = bar;
        percent = java.text.NumberFormat.getPercentInstance(view.getResources().getConfiguration().getLocales().get(0));
        bar.setMax(DONE);
    }

    void show(int started) {
        bar.setProgress(started);
        detail.setText(started > 0 ? percent.format(started / 100 / 100.0) : "");
    }
}
