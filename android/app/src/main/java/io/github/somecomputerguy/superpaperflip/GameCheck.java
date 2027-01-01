package io.github.somecomputerguy.superpaperflip;

import android.net.Uri;
import android.os.ParcelFileDescriptor;

/** "Check game file": reads all of the game, with a dialog that says how far it is (runtime/src/disc/image.h). */
final class GameCheck {
    private GameCheck() {}

    static void ask(MainActivity a, Runnable then) {
        final Uri game = Uri.parse(a.prefs.getString(MainActivity.GAME, ""));
        final GameDialog box = new GameDialog(a).title(R.string.opt_check_game).message(a.getString(R.string.check_game_running, 0)).button(R.string.check_stop, Native::stopCheck);
        box.setOnCancelListener(d -> Native.stopCheck());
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
            String[] found = {"", "", "", "", "no file"};
            boolean gone = false;
            try (ParcelFileDescriptor f = a.getContentResolver().openFileDescriptor(game, "r")) {
                if (f != null) found = Native.checkGame("fd:" + f.getFd());
            } catch (java.io.FileNotFoundException | SecurityException e) {
                android.util.Log.w("superpaperflip", "the check of the game: " + CrashReport.kind(e));
                gone = true;
            } catch (java.io.IOException | RuntimeException e) {
                android.util.Log.w("superpaperflip", "the check of the game: " + CrashReport.kind(e));
            }
            final String[] r = found;
            if (r[0].isEmpty() && r[3].isEmpty()) r[3] = MainActivity.fileName(a, game);
            final boolean lost = gone;
            a.runOnUiThread(() -> {
                if (a.isFinishing() || a.isDestroyed()) return;
                box.dismiss();
                if (!r[2].isEmpty()) {
                    then.run();
                    return;
                }
                final String text = lost ? a.getString(R.string.game_gone, a.prefs.getString(MainActivity.GAME_NAME, "")) : !r[4].isEmpty() ? a.getString(R.string.game_unreadable) : r[0].isEmpty() ? a.getString(R.string.check_damaged, r[3])
                        : a.getString(r[1].isEmpty() ? R.string.check_read_only : R.string.check_ok);
                new GameDialog(a).title(R.string.opt_check_game).message(text).cancelable(false).button(R.string.opt_ok, then).show();
            });
        }, "check").start();
    }
}
