package io.github.somecomputerguy.superpaperflip;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.IntentFilter;
import android.os.Build;

/** For answers that come to this app by a PendingIntent of its own: no other app can send them. */
final class OwnReceiver {
    private static final String PERMISSION = BuildConfig.APPLICATION_ID + ".OWN_BROADCASTS";

    private OwnReceiver() {}

    static void register(Context c, String action, BroadcastReceiver receiver) {
        final IntentFilter filter = new IntentFilter(action);
        if (Build.VERSION.SDK_INT >= 33) c.registerReceiver(receiver, filter, Context.RECEIVER_NOT_EXPORTED);
        else c.registerReceiver(receiver, filter, PERMISSION, null);  // these versions ignore the flag
    }
}
