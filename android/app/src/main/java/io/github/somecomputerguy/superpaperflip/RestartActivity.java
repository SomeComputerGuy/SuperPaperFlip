package io.github.somecomputerguy.superpaperflip;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.os.Process;

import java.io.File;

/**
 * Starts the game in a fresh process. Runs in its own process: ends the game's process, waits until it is gone so the
 * two never run side by side, then launches the game again.
 */
public final class RestartActivity extends Activity {
    static final String EXTRA_PID = "pid";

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
            runOnUiThread(() -> {
                Intent i = new Intent(this, MainActivity.class);
                i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK);
                startActivity(i);
                finish();
                Process.killProcess(Process.myPid());
            });
        }).start();
    }
}
