package io.github.somecomputerguy.superpaperflip;

import android.app.Activity;
import android.content.ClipData;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;

import java.io.File;
import java.util.Arrays;
import java.util.Comparator;

final class CrashLogs {
    private static final int KEEP = 10;

    private CrashLogs() {}

    static File work(Context c) {
        File f = c.getExternalFilesDir(null);
        return f != null ? f : c.getFilesDir();
    }

    static File dir(Context c) { return new File(work(c), "captures"); }

    static boolean isLogName(String n) { return n.matches("superpaperflip_[0-9A-Za-z.-]+_\\d{8}-\\d{6}\\.log"); }

    /** the newest crash log, or null; older ones than the last KEEP are deleted */
    static File newest(Context c) {
        File[] all = dir(c).listFiles((d, n) -> isLogName(n));
        if (all == null || all.length == 0) return null;
        Arrays.sort(all, Comparator.comparingLong(File::lastModified).reversed());
        for (int i = KEEP; i < all.length; i++) all[i].delete();
        return all[0];
    }

    static void share(Activity a, File log) {
        Uri u = CrashLogProvider.uri(log);
        Intent send = new Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_STREAM, u);
        send.setClipData(ClipData.newRawUri(null, u));  // the grant covers the clip data
        send.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        send.putExtra(Intent.EXTRA_SUBJECT, a.getString(R.string.crash_subject));
        a.startActivity(Intent.createChooser(send, a.getString(R.string.crash_share)));
    }
}
