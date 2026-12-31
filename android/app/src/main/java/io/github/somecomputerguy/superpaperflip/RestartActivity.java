package io.github.somecomputerguy.superpaperflip;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.os.Process;
import android.util.Log;

import java.io.File;

/**
 * Starts the game in a fresh process. Runs in its own process: ends the game's process, waits until it is gone so the
 * two never run side by side, empties a folder of its files or deletes a file if asked to, then launches the game again.
 */
public final class RestartActivity extends Activity {
    static final String EXTRA_RESTARTED = "restarted";  // to MainActivity: the app restarted itself
    static final String EXTRA_PID = "pid";
    static final String EXTRA_CLEAR = "clear";  // folders to empty, or files to delete, once the game can no longer write to it
    static final String EXTRA_SAFE = "safe";    // SafeStart
    static final String EXTRA_ALL = "all";      // with the folders in it

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        // a TV: not see-through. With nothing behind it once the game's process has ended, Android starts the TV's
        // launcher there, and it came to the front after the game had started again (a 3 GB TV box). Opaque, nothing is needed behind it.
        if (MainActivity.isTv(this)) {
            setTranslucent(false);
            getWindow().getDecorView().setBackgroundColor(0xFF000000);
        }
        int pid = getIntent().getIntExtra(EXTRA_PID, -1);
        String[] clear = getIntent().getStringArrayExtra(EXTRA_CLEAR);
        boolean all = getIntent().getBooleanExtra(EXTRA_ALL, false);
        new Thread(() -> {
            if (pid > 0) {
                Process.killProcess(pid);
                for (int i = 0; i < 100 && new File("/proc/" + pid).exists(); i++) {
                    try {
                        Thread.sleep(20);
                    } catch (InterruptedException ignored) {
                    }
                }
            }
            if (clear != null) for (String c : clear) empty(new File(c), all);
            runOnUiThread(() -> {
                Intent i = getIntent().getBooleanExtra(EXTRA_SAFE, false) ? new Intent().setClassName(this, SafeStart.ENTRY) : new Intent(this, MainActivity.class);
                i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK);
                i.putExtra(EXTRA_RESTARTED, System.currentTimeMillis());
                startActivity(i);
                finish();
                Process.killProcess(Process.myPid());
            });
        }).start();
    }

    // Android keeps this Intent and starts the app with it again later, from the recent apps. So it holds when the restart was.
    static boolean justNow(Intent i) {
        return Math.abs(System.currentTimeMillis() - i.getLongExtra(EXTRA_RESTARTED, 0)) < 60_000;
    }

    private static void empty(File folder, boolean all) {
        if (folder.isFile() && !folder.delete()) Log.w("superpaperflip", "not deleted: " + folder);
        File[] files = folder.listFiles();
        if (files == null) return;
        for (File f : files) {
            if (f.isDirectory()) {
                if (!all) continue;
                empty(f, true);
            }
            if (!f.delete()) Log.w("superpaperflip", "not deleted: " + f);
        }
    }
}
