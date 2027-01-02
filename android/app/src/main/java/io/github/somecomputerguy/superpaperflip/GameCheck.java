package io.github.somecomputerguy.superpaperflip;

import android.net.Uri;
import android.os.ParcelFileDescriptor;

/** "Check game file": reads all of the game, with a dialog that says how far it is (runtime/src/disc/image.h). */
final class GameCheck {
    private GameCheck() {}

    static void ask(MainActivity a, Runnable then) {
        final Uri game = Uri.parse(a.prefs.getString(MainActivity.GAME, ""));
        final int number = Native.newCheck();
        final boolean[] over = {false};
        final Runnable stop = () -> {
            if (over[0]) return;
            over[0] = true;
            Native.stopCheck();
            then.run();  // not after the check: its file may still be waited for
        };
        final GameDialog box = new GameDialog(a).title(R.string.opt_check_game).message(a.getString(R.string.check_game_running, 0)).button(R.string.check_stop, stop);
        box.setOnCancelListener(d -> stop.run());
        box.show();
        final Runnable look = new Runnable() {
            @Override
            public void run() {
                if (!box.isShowing()) return;
                box.setMessage(a.getString(R.string.check_game_running, Native.checked()));
                box.getWindow().getDecorView().postDelayed(this, 500);
            }
        };
        box.getWindow().getDecorView().postDelayed(look, 500);
        new Thread(() -> {
            String[] found = {"", "", "", "game_unreadable"};
            try (ParcelFileDescriptor f = a.getContentResolver().openFileDescriptor(game, "r")) {
                if (f != null) found = Native.checkGame(MainActivity.nativePath(game, f), number);
            } catch (java.io.FileNotFoundException | SecurityException e) {
                android.util.Log.w("superpaperflip", "the check of the game: " + CrashReport.kind(e));
                found[3] = "game_gone";
            } catch (java.io.IOException | RuntimeException e) {
                android.util.Log.w("superpaperflip", "the check of the game: " + CrashReport.kind(e));
            }
            final String[] r = found;
            if (r[0].isEmpty() && r[2].isEmpty()) r[2] = MainActivity.fileName(a, game);
            a.runOnUiThread(() -> {
                if (over[0] || a.isFinishing() || a.isDestroyed()) return;
                over[0] = true;
                box.dismiss();
                final String text = !r[3].isEmpty() ? a.notOpened(r[3], a.prefs.getString(MainActivity.GAME_NAME, "")) : r[0].isEmpty() ? a.getString(R.string.check_damaged, r[2])
                        : a.getString(r[1].isEmpty() ? R.string.check_read_only : R.string.check_ok);
                new GameDialog(a).title(R.string.opt_check_game).message(text).cancelable(false).button(R.string.opt_ok, then).show();
            });
        }, "check").start();
    }
}
