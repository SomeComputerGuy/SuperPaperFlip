package io.github.somecomputerguy.superpaperflip;

import android.content.Context;
import android.content.SharedPreferences;
import android.os.Environment;
import android.os.Handler;
import android.os.HandlerThread;
import android.util.Log;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;
import java.util.Properties;

/** The folders of the player's own for the saves, the save states and the settings (runtime/src/folders.h), by their paths: the game itself reads and writes there. */
final class Folders {
    static final int SAVE = 0, STATES = 1, SETTINGS = 2;
    static final int GOOD = 0, SAME = 1, INSIDE = 2;
    static final int DONE = 0, STOPPED = 1, NO_SPACE = 2, NOT_WRITTEN = 3, NOT_NOTED = 5;
    private static final String[] NAMES = {"save", "states", "settings.properties"};
    private static final String UNWRITTEN = "unwritten";
    private static final long WRITE_AFTER_MS = 500;

    private static final String[] chosen = new String[NAMES.length];
    private static boolean loaded, copyTried;
    private static int job = -1;

    private Folders() {}

    private static File list(Context c) { return new File(c.getNoBackupFilesDir(), "folders"); }

    private static File base(Context c) { return CrashLogs.work(c); }

    static synchronized void loadOnce(Context c) {
        if (!loaded) load(c);
    }

    static synchronized void load(Context c) {
        loaded = true;
        java.util.Arrays.fill(chosen, null);
        job = -1;
        try {
            for (String line : new String(Files.readAllBytes(list(c).toPath()), StandardCharsets.UTF_8).split("\n"))
                for (int k = 0; k < NAMES.length; k++) {
                    if (line.startsWith(NAMES[k] + "=")) chosen[k] = line.substring(NAMES[k].length() + 1);
                    else if (line.startsWith("job=" + NAMES[k] + "|")) job = k;
                }
        } catch (IOException none) {
            Log.i("superpaperflip", "all files are in the usual folders");
        }
    }

    static synchronized boolean custom(int kind) { return chosen[kind] != null; }

    /** Once per process: when the list cannot be written, it still names the copy. */
    static synchronized int copyWaits() { return copyTried ? -1 : job; }

    static File in(int kind, File folder) { return new File(folder, NAMES[kind]); }

    static synchronized File at(File base, int kind) { return chosen[kind] != null ? new File(chosen[kind]) : in(kind, base); }

    static File save(Context c) { return at(base(c), SAVE); }

    static File states(Context c) { return at(base(c), STATES); }

    /** Android deletes these folders with the app, on every drive. */
    static boolean ofApp(Context c, String path) {
        String at = path;
        try {
            at = new File(path).getCanonicalPath();
        } catch (IOException e) {
            Log.w("superpaperflip", "a path: " + CrashReport.kind(e));
        }
        final String own = java.util.regex.Pattern.quote(c.getPackageName());
        for (String p : new String[] {path, at}) if ((p + "/").matches("(?i).*/(android/(data|media|obb)|data/data|data/user(_de)?/\\d+)/" + own + "/.*")) return true;
        return (at + "/").startsWith(c.getDataDir().getPath() + "/");
    }

    static boolean allowed() { return Environment.isExternalStorageManager(); }

    /** the kinds with a folder of the player's own */
    static List<Integer> customOnes() {
        List<Integer> l = new ArrayList<>();
        for (int k = 0; k < NAMES.length; k++) if (custom(k)) l.add(k);
        return l;
    }

    static List<Integer> missing(File base) {
        List<Integer> l = new ArrayList<>();
        for (int k = 0; k < NAMES.length; k++) {
            if (!custom(k)) continue;
            File f = at(base, k);
            boolean there = k == SETTINGS ? f.isFile() && f.getParentFile().canWrite() : f.isDirectory() && f.canWrite();
            if (!there || !allowed()) l.add(k);
        }
        return l;
    }

    static void start(Context c) {
        Native.foldersStart(list(c).getPath(), base(c).getPath());
        load(c);
    }

    static int fit(Context c, int kind, File to) { return Native.folderFit(list(c).getPath(), base(c).getPath(), kind, to.getPath()); }

    static boolean use(Context c, int kind, File to) { return Native.folderUse(list(c).getPath(), base(c).getPath(), kind, to.getPath()); }

    static boolean copyLater(Context c, int kind, File to) { return Native.folderCopyLater(list(c).getPath(), base(c).getPath(), kind, to.getPath()); }

    static long[] copyNow(Context c) {
        synchronized (Folders.class) {
            copyTried = true;
        }
        try {
            return Native.folderCopyNow(list(c).getPath(), base(c).getPath());
        } finally {
            load(c);
        }
    }

    static List<Object[]> old(Context c) {
        List<Object[]> l = new ArrayList<>();
        for (String s : Native.foldersOld(list(c).getPath(), base(c).getPath())) l.add(new Object[] {s.charAt(0) - '0', new File(s.substring(2)), s.charAt(1) == '+'});
        return l;
    }

    static boolean dropOld(Context c, int kind, File at) { return Native.folderDropOld(list(c).getPath(), base(c).getPath(), kind, at.getPath()); }

    static boolean deleteLater(Context c, int kind) { return Native.folderDeleteLater(list(c).getPath(), base(c).getPath(), kind); }

    static boolean delete(Context c) { return Native.foldersDelete(list(c).getPath(), base(c).getPath()); }

    private static SharedPreferences prefs(Context c) { return c.getSharedPreferences("settings", Context.MODE_PRIVATE); }

    private static SharedPreferences state(Context c) { return c.getSharedPreferences("folders", Context.MODE_PRIVATE); }

    /** Those in a file of the player's own, which are to be used from this start on, or null. */
    static Properties ownSettings(Context c) {
        if (!custom(SETTINGS) || !allowed() || state(c).getBoolean(UNWRITTEN, false)) return null;
        File f = at(null, SETTINGS);
        return f.isFile() ? read(f) : null;
    }

    private static Properties read(File f) {
        Properties p = new Properties();
        try (java.io.InputStream in = Files.newInputStream(f.toPath())) {
            p.load(in);
        } catch (IOException | IllegalArgumentException e) {
            Log.w("superpaperflip", "settings: " + CrashReport.kind(e));
            return null;
        }
        return p;
    }

    static boolean take(Context c, Properties p) { return p.isEmpty() || p.equals(Backup.settings(prefs(c))) || Backup.use(p, prefs(c)); }

    static boolean write(Context c, File f) {
        Properties p = Backup.settings(prefs(c));
        java.io.ByteArrayOutputStream text = new java.io.ByteArrayOutputStream();
        try {
            p.store(text, null);
        } catch (IOException e) {
            return false;
        }
        return Native.folderWrite(f.getPath(), text.toByteArray());
    }

    /** Settings at another place, with those that are there kept under another name. false: all is as before. */
    static boolean moveSettings(Context c, File to) {
        final File kept = to.exists() ? keepSettings(to) : null;
        if (to.exists()) return false;
        if (write(c, to) && use(c, SETTINGS, to)) return true;
        if (to.exists() && !to.delete() || kept != null && !kept.renameTo(to)) Log.w("superpaperflip", "the settings from before have another name now");
        return false;
    }

    private static File keepSettings(File f) {
        String day = new java.text.SimpleDateFormat("yyyyMMdd-HHmmss", java.util.Locale.ROOT).format(new java.util.Date());
        File to = new File(f.getParentFile(), "settings-before-" + day + ".properties");
        return !to.exists() && f.renameTo(to) ? to : null;
    }

    private static Handler writer;  // it takes the lock of this class: never wait for it with the lock
    private static SharedPreferences.OnSharedPreferenceChangeListener watch;

    static synchronized void watchSettings(Context activity) {
        if (watch != null) return;
        Context c = activity.getApplicationContext();
        HandlerThread t = new HandlerThread("settings-folder");
        t.start();
        writer = new Handler(t.getLooper());
        Runnable write = () -> writeSettings(c);
        watch = (p, key) -> {
            if (!custom(SETTINGS) || key != null && Backup.stays(key)) return;
            if (!state(c).getBoolean(UNWRITTEN, false)) state(c).edit().putBoolean(UNWRITTEN, true).commit();
            writer.removeCallbacks(write);
            writer.postDelayed(write, WRITE_AFTER_MS);
        };
        prefs(c).registerOnSharedPreferenceChangeListener(watch);
        if (state(c).getBoolean(UNWRITTEN, false)) writer.post(write);
    }

    /** The settings that are in this file, which is theirs from the next start on. The one until now keeps what it has. false: all is as before. */
    static boolean takeSettings(Context activity, File from) {
        Context c = activity.getApplicationContext();
        prefs(c).unregisterOnSharedPreferenceChangeListener(watch);
        java.util.concurrent.FutureTask<Boolean> take = new java.util.concurrent.FutureTask<>(() -> {
            writer.removeCallbacksAndMessages(null);
            if (state(c).getBoolean(UNWRITTEN, false)) writeSettings(c);
            final Properties before = Backup.settings(prefs(c));
            final Properties theirs = read(from);
            if (theirs == null || !take(c, theirs)) return false;
            if (!use(c, SETTINGS, from)) {
                Backup.use(before, prefs(c));
                return false;
            }
            state(c).edit().putBoolean(UNWRITTEN, false).commit();
            return true;
        });
        writer.post(take);  // after a write that has begun
        boolean taken = false;
        try {
            taken = take.get();
        } catch (InterruptedException | java.util.concurrent.ExecutionException e) {
            Log.w("superpaperflip", "settings not taken: " + CrashReport.kind(e));
        }
        if (!taken) prefs(c).registerOnSharedPreferenceChangeListener(watch);
        return taken;
    }

    private static void writeSettings(Context c) {
        if (!custom(SETTINGS)) {
            state(c).edit().putBoolean(UNWRITTEN, false).apply();
            return;
        }
        File f = at(null, SETTINGS);
        if (f.isFile() && allowed() && write(c, f)) state(c).edit().putBoolean(UNWRITTEN, false).apply();
        else Log.w("superpaperflip", "settings not written to the player's own file");
    }
}
