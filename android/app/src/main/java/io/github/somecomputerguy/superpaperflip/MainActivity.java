package io.github.somecomputerguy.superpaperflip;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.SharedPreferences;
import android.os.Build;
import android.os.Bundle;
import android.system.ErrnoException;
import android.system.Os;
import android.util.Log;
import android.view.Gravity;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.io.File;

/** The start page. */
public final class MainActivity extends Activity {
    private static final String TAG = "superpaperflip", CRASH_SEEN = "crash_seen";
    private static boolean loaded;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        load();
        setContentView(page());
        SharedPreferences prefs = getSharedPreferences("settings", MODE_PRIVATE);
        File log = CrashLogs.newest(this);
        if (log == null || log.getName().equals(prefs.getString(CRASH_SEEN, ""))) return;
        prefs.edit().putString(CRASH_SEEN, log.getName()).apply();
        new AlertDialog.Builder(this).setTitle(R.string.crash_title).setMessage(R.string.crash_text_report)
                .setPositiveButton(R.string.compile_continue, null)
                .setNeutralButton(R.string.crash_share, (d, i) -> CrashLogs.share(this, log)).show();
    }

    private void load() {
        if (loaded) return;
        loaded = true;
        setenv("SUPERPAPERFLIP_APP_VERSION", BuildConfig.VERSION_NAME);
        System.loadLibrary("superpaperflip");
        File work = CrashLogs.work(this);
        Native.init(work.getAbsolutePath(), new File(work, "save").getAbsolutePath(), new File(getCacheDir(), "shaders").getAbsolutePath(),
                new File(getCacheDir(), "code").getAbsolutePath());
        Native.setCrashInfo("app", "App " + BuildConfig.VERSION_NAME + ", Android " + Build.VERSION.RELEASE + " (API " + Build.VERSION.SDK_INT + "), "
                + Build.MANUFACTURER + " " + Build.MODEL + "\napp commit " + Native.buildCommit());
    }

    private static void setenv(String k, String v) {
        try {
            Os.setenv(k, v, true);
        } catch (ErrnoException e) {
            Log.w(TAG, "setenv " + k, e);
        }
    }

    private LinearLayout page() {
        int gap = Math.round(24 * getResources().getDisplayMetrics().density);
        LinearLayout page = new LinearLayout(this);
        page.setOrientation(LinearLayout.VERTICAL);
        page.setGravity(Gravity.CENTER);
        page.setPadding(gap, gap, gap, gap);
        page.addView(text(getString(R.string.app_name), 32));
        page.addView(text(getString(R.string.no_game_support), 18));
        Button about = new Button(this);
        about.setText(R.string.menu_about);
        about.setAllCaps(false);
        about.setOnClickListener(v -> about());
        LinearLayout.LayoutParams at = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        at.topMargin = gap;
        page.addView(about, at);
        about.requestFocus();
        return page;
    }

    private TextView text(String s, int size) {
        TextView t = new TextView(this);
        t.setText(s);
        t.setTextSize(size);
        t.setTextColor(0xFFFFFFFF);
        t.setGravity(Gravity.CENTER);
        return t;
    }

    private void about() {
        new AlertDialog.Builder(this).setTitle(R.string.menu_about)
                .setMessage(getString(R.string.app_name) + " " + BuildConfig.VERSION_NAME + " (" + Native.buildCommit() + ")\n\n" + Native.licenses())
                .setPositiveButton(R.string.opt_ok, null).show();
    }
}
