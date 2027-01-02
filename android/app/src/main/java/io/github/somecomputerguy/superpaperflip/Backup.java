package io.github.somecomputerguy.superpaperflip;

import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.net.Uri;
import android.os.CancellationSignal;
import android.os.FileUtils;
import android.os.ParcelFileDescriptor;
import android.provider.DocumentsContract;
import android.system.ErrnoException;
import android.system.Os;
import android.text.TextUtils;
import android.util.Log;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileNotFoundException;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Date;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Properties;
import java.util.Set;
import java.util.concurrent.Callable;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.locks.ReentrantLock;

/** Back up and Restore, and the saves from before: the dialogs and the settings. The files are read and written in runtime/src/backup.h. */
final class Backup {
    static final int CREATE = 5, FILES = 6, FOLDER = 7;
    private static final String TAG = "superpaperflip", WHOLE = "backup.zip", SETTINGS_NOW = "settings.properties", DOLPHIN = "dolphin";  // the files are in the cache folder
    // not of use on another device, or not the player's
    private static final Set<String> STAYS = Set.of(MainActivity.GAME, MainActivity.GAME_NAME, MainActivity.ACCEPTED, "crash_seen_ms", "exit_seen_ms", "crash_shared", "phone_gl_version", "gpu_driver", "fg_risk_ok",
            "start_skip", "start_trying", Updater.AUTO, Updater.WAIT, Updater.FAILED, Updater.SKIPPED, "device_id");
    private static final Map<String, Integer> TEXTS = Map.ofEntries(Map.entry("files_not_written", R.string.files_not_written), Map.entry("backup_unreadable", R.string.backup_unreadable),
            Map.entry("backup_damaged", R.string.backup_damaged), Map.entry("restore_unreadable", R.string.restore_unreadable), Map.entry("backup_nothing_files", R.string.backup_nothing_files),
            Map.entry("backup_nothing_folder", R.string.backup_nothing_folder), Map.entry("backup_nothing_read", R.string.backup_nothing_read), Map.entry("backup_wii_key", R.string.backup_wii_key),
            Map.entry("backup_wii_wrong_key", R.string.backup_wii_wrong_key), Map.entry("backup_states_other_app", R.string.backup_states_other_app),
            Map.entry("backup_states_other_edition", R.string.backup_states_other_edition), Map.entry("backup_states_damaged", R.string.backup_states_damaged),
            Map.entry("backup_older_gone", R.string.backup_older_gone), Map.entry("backup_not_placed", R.string.backup_not_placed), Map.entry("backup_not_whole", R.string.backup_not_whole),
            Map.entry("restore_not_ended", R.string.restore_not_ended));
    // these are sentences of their own
    private static final Set<String> SENTENCES = Set.of("backup_nothing_files", "backup_nothing_folder", "backup_nothing_read", "backup_wii_key", "backup_wii_wrong_key", "backup_older_gone");

    private final MainActivity a;
    private static final int SAVE = 1, STATES = 2, SETTINGS = 4;  // the first two as in Native
    private boolean save, states, settings;  // as ticked

    Backup(MainActivity a) { this.a = a; }

    // ---- to a file

    void make() {
        a.read(() -> {
            final int there = Native.backupThere();
            return new long[] {there, (there & 2) != 0 ? Native.backupStatesSize() : 0};
        }, (now, found) -> { if (found != null) now.backup.make((int) found[0], found[1]); });
    }

    private void make(int there, long statesSize) {
        save = (there & 1) != 0;
        states = (there & 2) != 0;
        settings = true;
        GameDialog d = new GameDialog(a).title(R.string.opt_export);
        if (save) d.toggle(a.getString(R.string.backup_save), true, on -> save = on);
        if (states) d.toggle(a.getString(R.string.backup_states, Math.round(statesSize / 1048576.0)), true, on -> states = on);
        d.toggle(a.getString(R.string.backup_settings), true, on -> settings = on);
        d.button(R.string.opt_cancel, null).button(R.string.backup_save_file, () -> pickNew(chosen())).needsToggle();
        a.showHeld(d);
    }

    private String fileName(int what) {
        String only = Integer.bitCount(what) > 1 ? ""
                : a.getString(what == SAVE ? R.string.backup_name_save : what == STATES ? R.string.backup_name_states : R.string.backup_name_settings) + "-";
        return ("SuperPaperFlip-" + only + new SimpleDateFormat("yyyy-MM-dd-HH.mm", Locale.ROOT).format(new Date()) + ".zip")
                .replaceAll("[\\\\/:*?\"<>|\\p{Cntrl}]", "").replace(' ', '-');
    }

    private int chosen() { return (save ? SAVE : 0) | (states ? STATES : 0) | (settings ? SETTINGS : 0); }

    private void pickNew(int what) {
        if (pick(new Intent(Intent.ACTION_CREATE_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("application/zip").putExtra(Intent.EXTRA_TITLE, fileName(what)), CREATE | what << MainActivity.WITH)) return;
        a.pickPlace(R.string.folder_choose, folder -> write(Uri.fromFile(new File(folder, fileName(what))), what));
    }

    private boolean pick(Intent i, int request) {
        if (!a.hasPicker()) return false;
        try {
            a.startActivityForResult(i, request);
            return true;
        } catch (ActivityNotFoundException e) {
            Log.w(TAG, "no file chooser: " + e);
            return false;
        }
    }

    private static File free(File wanted) {
        File to = wanted;
        for (int i = 2; to.exists(); i++) to = new File(wanted.getPath().replaceAll("\\.zip$", "-" + i + ".zip"));
        return to;
    }

    /** To a document, or to a new file with that name. */
    private void write(Uri to, int what) {
        final int parts = what & (SAVE | STATES);
        final boolean all = (what & SETTINGS) != 0;
        a.withProgress(R.string.backup_exporting, () -> {
            File own = null;
            try {
                if (all) own = settingsNow();
                final File file = "file".equals(to.getScheme()) ? free(new File(to.getPath())) : null;
                final String error = file != null ? writeFile(file, parts, own) : writeDocument(to, parts, own);
                return new String[] {error, !error.isEmpty() ? "" : file != null ? file.getName() : MainActivity.fileName(a, to)};
            } catch (IOException | RuntimeException e) {
                Log.w(TAG, "backup: " + CrashReport.kind(e));
                return new String[] {"files_not_written", ""};
            } finally {
                delete(own);
            }
        }, (now, r) -> now.backup.written(r == null ? null : r[0], r == null ? "" : r[1], what));
    }

    private void written(String error, String name, int what) {
        if ("backup_in_app".equals(error))
            new GameDialog(a).title(R.string.backup_title).message(R.string.backup_in_app).button(R.string.opt_cancel, null).button(R.string.backup_save_file, () -> pickNew(what)).show();
        else if (error == null || !error.isEmpty()) failed(error);
        else tell(a.getString(R.string.backup_exported, name));
    }

    private File settingsNow() throws IOException {
        final File file = new File(a.getCacheDir(), SETTINGS_NOW);
        try (OutputStream out = new FileOutputStream(file)) {
            settings(a.prefs).store(out, null);
        }
        return file;
    }

    private String writeFile(File to, int parts, File own) {
        return Folders.ofApp(a, to.getPath()) ? "backup_in_app" : Native.backupWriteTo(to.getPath(), parts, own == null ? null : own.getPath(), unfinished(a).getPath());
    }

    /** A document of another app can only be written where it is. So one that replaces an older backup is made whole before that is touched. */
    private String writeDocument(Uri to, int parts, File own) throws IOException {
        long before = -1;  // its size; -1: not known
        boolean room = true;
        String at = "";
        final File whole = new File(a.getCacheDir(), WHOLE);
        try (ParcelFileDescriptor f = a.getContentResolver().openFileDescriptor(to, "r")) {
            if (f != null) {
                before = f.getStatSize();
                at = Os.readlink("/proc/self/fd/" + f.getFd());
            }
        } catch (IOException | RuntimeException | ErrnoException e) {
            Log.w(TAG, "a document that cannot be read: " + CrashReport.kind(e));
        }
        if ((a.getPackageName() + ".files").equals(to.getAuthority()) || Folders.ofApp(a, at)) {
            if (before == 0) remove(to);  // Android has made it for this
            return "backup_in_app";
        }
        if (before == 0) {
            String error = "files_not_written";
            try {
                error = into(to, f -> Native.backupWrite(f.getFd(), parts, own == null ? null : own.getPath()));
            } finally {
                if (!error.isEmpty()) remove(to);  // no half backup stays behind
            }
            return error;
        }
        try {
            final String error;
            try (ParcelFileDescriptor f = ParcelFileDescriptor.open(whole, ParcelFileDescriptor.MODE_WRITE_ONLY | ParcelFileDescriptor.MODE_CREATE | ParcelFileDescriptor.MODE_TRUNCATE)) {
                error = Native.backupWrite(f.getFd(), parts, own == null ? null : own.getPath());
            }
            if (!error.isEmpty()) return error;
            try (ParcelFileDescriptor f = a.getContentResolver().openFileDescriptor(to, "r")) {
                room = f == null || Native.backupHasRoom(f.getFd(), whole.length());
            } catch (IOException | RuntimeException e) {
                Log.w(TAG, "the free space is not known: " + CrashReport.kind(e));
            }
            if (!room) return "files_not_written";
            String copied = "backup_older_gone";
            try (ParcelFileDescriptor from = ParcelFileDescriptor.open(whole, ParcelFileDescriptor.MODE_READ_ONLY)) {
                copied = into(to, f -> Native.backupCopyOver(from.getFd(), f.getFd()) ? "" : "backup_older_gone");
            } catch (FileNotFoundException | SecurityException e) {  // not opened, so nothing has changed
                Log.w(TAG, "backup: " + CrashReport.kind(e));
                return "files_not_written";
            } catch (IOException | RuntimeException e) {
                Log.w(TAG, "backup: " + CrashReport.kind(e));
            }
            if (!copied.isEmpty()) remove(to);
            return copied;
        } finally {
            delete(whole);
        }
    }

    private interface Writing { String to(ParcelFileDescriptor file); }

    private String into(Uri to, Writing write) throws IOException {
        try (ParcelFileDescriptor f = a.getContentResolver().openFileDescriptor(to, "wt")) {
            if (f == null) throw new FileNotFoundException(to.toString());
            final String error = write.to(f);
            if (f.canDetectErrors()) f.checkError();
            return error;
        }
    }

    private static File unfinished(Context c) { return new File(c.getNoBackupFilesDir(), "backup-unfinished"); }

    private static void delete(File file) {
        if (file != null && file.exists() && !file.delete()) Log.w(TAG, "a file of ours is not deleted");
    }

    /** What was there under this name stays until all of the new file is on the drive. */
    static void copyWhole(Context c, File from, File to) throws IOException {
        final File part = new File(to.getPath() + ".new");
        Files.write(unfinished(c).toPath(), part.getPath().getBytes(StandardCharsets.UTF_8));
        try {
            try (FileInputStream in = new FileInputStream(from); FileOutputStream out = new FileOutputStream(part)) {
                FileUtils.copy(in, out);
                out.getFD().sync();
            }
            if (!part.renameTo(to)) throw new IOException("not renamed: " + part);
        } finally {
            delete(part);
            if (!part.exists()) delete(unfinished(c));
        }
    }

    /** At the start: what is left of a backup, of a look at Dolphin's folder, or of MainActivity.fetch(), that was cut short. */
    static void removeUnfinished(Context c) {
        Native.backupRemoveUnfinished(unfinished(c).getPath());
        delete(new File(c.getCacheDir(), WHOLE));
        delete(new File(c.getCacheDir(), SETTINGS_NOW));
        SaveFolder.clear(new File(c.getCacheDir(), DOLPHIN));
        final File[] fetched = c.getCacheDir().listFiles((in, name) -> name.startsWith(MainActivity.FETCHED) && name.endsWith(".tmp"));
        if (fetched != null) for (File f : fetched) delete(f);
    }

    private void remove(Uri document) {
        try {
            if (!DocumentsContract.deleteDocument(a.getContentResolver(), document)) Log.w(TAG, "a part of a backup stays");
        } catch (FileNotFoundException | RuntimeException e) {
            Log.w(TAG, "a part of a backup stays: " + CrashReport.kind(e));
        }
    }

    private void tell(String text) { a.showHeld(new GameDialog(a).title(R.string.backup_title).message(text).button(R.string.opt_ok, null)); }

    private void failed(String error) { failed(error, ""); }

    private void failed(String error, String leftOut) {
        if (error != null && error.startsWith("space ")) {
            tell(a.getString(R.string.space_title) + "\n\n" + a.spaceText(error) + "\n" + FilePage.shown(a, new File(error.split(" ", 4)[3])));
            return;
        }
        final String words = a.getString(text(error));
        tell((error != null && SENTENCES.contains(error) ? words : a.getString(R.string.backup_failed, words)) + (leftOut.isEmpty() ? "" : "\n\n" + a.getString(R.string.backup_file_damaged, leftOut)));
    }

    static int text(String error) {
        final Integer text = error == null ? null : TEXTS.get(error);
        return text == null ? R.string.files_not_written : text;
    }

    // ---- the settings, each with its type

    static boolean stays(String key) { return STAYS.contains(key); }

    /** Android's own backup brings the whole file of another device. */
    static void forgetOtherDevice(SharedPreferences prefs, String device) {
        final String before = prefs.getString("device_id", null);
        if (device == null || device.equals(before)) return;
        final SharedPreferences.Editor e = prefs.edit();
        if (before != null) for (String k : STAYS) e.remove(k);
        e.putString("device_id", device).commit();
    }

    static Properties settings(SharedPreferences prefs) {
        Properties p = new Properties();
        for (Map.Entry<String, ?> e : prefs.getAll().entrySet()) {
            final Object v = e.getValue();
            final String type = v instanceof String ? "s:" : v instanceof Boolean ? "b:" : v instanceof Integer ? "i:" : v instanceof Float ? "f:" : null;
            if (type != null && !STAYS.contains(e.getKey())) p.setProperty(e.getKey(), type + v);
        }
        return p;
    }

    static SharedPreferences inUse;  // since the start of the app

    static boolean takeSettings(File file) {
        final SharedPreferences prefs = inUse;
        if (prefs == null) return false;
        Properties p = new Properties();
        try (InputStream in = new FileInputStream(file)) {
            p.load(in);
        } catch (IOException | IllegalArgumentException e) {
            Log.w(TAG, "settings: " + CrashReport.kind(e));
            return false;
        }
        return p.equals(settings(prefs)) || use(p, prefs);
    }

    static boolean use(Properties p, SharedPreferences prefs) {
        final Properties before = settings(prefs);
        if (put(p, prefs).commit()) return true;
        put(before, prefs).apply();  // Android uses the new ones already, although it could not write them
        return false;
    }

    private static SharedPreferences.Editor put(Properties p, SharedPreferences prefs) {
        final Map<String, ?> now = prefs.getAll();
        SharedPreferences.Editor to = prefs.edit();
        for (String k : now.keySet()) if (!STAYS.contains(k)) to.remove(k);
        for (String k : p.stringPropertyNames()) {
            final String v = p.getProperty(k), value = v.length() < 2 ? "" : v.substring(2);
            final Class<?> type = v.startsWith("s:") ? String.class : v.startsWith("b:") ? Boolean.class : v.startsWith("i:") ? Integer.class : v.startsWith("f:") ? Float.class : null;
            final Object own = now.get(k);
            if (type == null || STAYS.contains(k) || (own != null && !type.isInstance(own))) continue;
            if (type == String.class) to.putString(k, value);
            else if (type == Boolean.class) to.putBoolean(k, value.equals("true"));
            else
                try {
                    if (type == Integer.class) to.putInt(k, Integer.parseInt(value));
                    else to.putFloat(k, Float.parseFloat(value));
                } catch (NumberFormatException e) {
                    Log.w(TAG, "a setting that is no number: " + k);
                }
        }
        return to;
    }

    // ---- from files, from Dolphin, from before

    private static final class Found {
        final String error, slots, leftOut, other;
        final boolean save, settings;

        final boolean has;  // there is a save already
        final int number;

        Found(String[] f, int number) {
            this.number = number;
            has = (Native.backupThere() & 1) != 0;
            error = f[0];
            save = !f[1].isEmpty();
            slots = f[2];
            settings = !f[3].isEmpty();
            leftOut = f[4];
            other = f[5];
        }
    }

    void chooseFiles() {
        new GameDialog(a).title(R.string.opt_import).message(a.getString(R.string.backup_import_how) + (a.hasPicker() ? " " + a.getString(R.string.backup_import_more) : ""))
                .button(R.string.opt_cancel, null).button(R.string.backup_choose_files, () -> {
                    if (pick(new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*").putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true), FILES)) return;
                    a.pickFile(R.string.backup_choose_files, new String[] {".zip", "wiimario00", "wiimario01", "wiimario02", "wiimario03", "data.bin", ".state"}, file -> {
                        // the key lies beside it
                        if (file.getName().equalsIgnoreCase("data.bin")) look((number, unwanted) -> Native.backupReadFolder(file.getParent(), number));
                        else read(List.of(Uri.fromFile(file)));
                    });
                }).show();
    }

    void chooseFolder() {
        if (!pick(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), FOLDER)) a.pickFile(R.string.backup_dolphin, null, folder -> look((number, unwanted) -> Native.backupReadFolder(folder.getPath(), number)));
    }

    boolean back(int request, int what, boolean ok, Intent data) {
        if (request != CREATE && request != FILES && request != FOLDER) return false;
        if (!ok || data == null) return true;
        final Uri one = data.getData();
        if (request == FILES && data.getClipData() != null) {
            List<Uri> all = new ArrayList<>();
            for (int i = 0; i < data.getClipData().getItemCount(); i++) all.add(data.getClipData().getItemAt(i).getUri());
            read(all);
        } else if (one == null) return true;
        else if (request == CREATE) write(one, what);
        else if (request == FILES) read(List.of(one));
        else look((number, unwanted) -> {
            final File copy = new File(a.getCacheDir(), DOLPHIN);
            SaveFolder.clear(copy);
            try {
                final boolean whole = SaveFolder.copy(a.getContentResolver(), one, copy, unwanted);
                final String[] r = Native.backupReadFolder(copy.getPath(), number);
                if (!whole && r[0].equals("backup_nothing_folder")) r[0] = "backup_nothing_read";
                return r;
            } finally {
                SaveFolder.clear(copy);
            }
        });
        return true;
    }

    private void read(List<Uri> files) {
        look((number, unwanted) -> {
            List<ParcelFileDescriptor> open = new ArrayList<>();
            try {
                String[] names = new String[files.size()];
                int[] descriptors = new int[files.size()];
                for (int i = 0; i < names.length; i++) {
                    names[i] = MainActivity.fileName(a, files.get(i));
                    descriptors[i] = -1;  // cannot be read: the native side tells it
                    try {
                        final ParcelFileDescriptor f = a.getContentResolver().openFileDescriptor(files.get(i), "r", unwanted);
                        if (f == null) continue;
                        open.add(f);
                        descriptors[i] = f.getFd();
                    } catch (IOException | RuntimeException e) {
                        Log.w(TAG, "a file cannot be read: " + CrashReport.kind(e));
                    }
                }
                return Native.backupRead(names, descriptors, number);
            } finally {
                for (ParcelFileDescriptor f : open) f.close();
            }
        });
    }

    private static final ReentrantLock FOUND = new ReentrantLock();  // held by who uses what the native side keeps of the files that were found
    private static final long FOUND_WAIT_S = 10;
    private static final AtomicInteger numbers = new AtomicInteger();
    private static int looks;  // with FOUND: the number of the last one

    private interface Look { String[] at(int number, CancellationSignal unwanted) throws Exception; }

    /** Looking can be given up, and ends soon then. One that hangs keeps FOUND: what comes after it waits, and can be given up as well. */
    private void look(Look work) {
        final int number = numbers.incrementAndGet();
        final CancellationSignal unwanted = new CancellationSignal();
        a.readLong(R.string.backup_scanning, () -> {
            FOUND.lock();
            try {
                if (unwanted.isCanceled()) return null;
                looks = number;
                final String[] r = work.at(number, unwanted);
                if (!unwanted.isCanceled()) return new Found(r, number);
                Native.backupForget();
                return null;
            } finally {
                FOUND.unlock();
            }
        }, (now, f) -> {
            if (f == null) now.backup.failed("files_not_written");
            else if (!f.error.isEmpty()) now.backup.failed(f.error, f.leftOut);
            else now.backup.choose(f);
        }, now -> {
            unwanted.cancel();
            Native.backupStop(number);
        });
    }

    private static void forget(Found f) {
        new Thread(() -> {
            FOUND.lock();
            if (looks == f.number) Native.backupForget();
            FOUND.unlock();
        }, "files").start();
    }

    /** A change, which nobody can give up: it does not wait for a look that hangs. */
    private static String[] withFound(Callable<String[]> work) throws Exception {
        if (!FOUND.tryLock(FOUND_WAIT_S, TimeUnit.SECONDS)) throw new IOException("the files found before are still read");
        try {
            return work.call();
        } finally {
            FOUND.unlock();
        }
    }

    private void choose(Found f) {
        final boolean has = f.has, saveAlone = f.slots.isEmpty() && !f.settings;
        save = f.save && (!has || saveAlone);
        states = !f.slots.isEmpty();
        settings = f.settings;
        String about = "";
        if (f.save && !f.other.isEmpty()) about += a.getString(R.string.backup_other_region, a.region(f.other), a.region(Native.gameVersion())) + "\n\n";
        if (!f.leftOut.isEmpty()) about += a.getString(R.string.backup_file_damaged, f.leftOut) + "\n\n";
        if (f.save || f.settings) about += a.getString(R.string.backup_import_note);
        GameDialog d = new GameDialog(a).title(R.string.backup_import_title);
        if (!about.isEmpty()) d.message(about.trim());
        if (f.save) d.toggle(a.getString(has ? R.string.backup_import_save : R.string.backup_save), save, on -> save = on);
        if (states) d.toggle(a.getString(R.string.backup_import_states, f.slots), true, on -> states = on);
        if (f.settings) d.toggle(a.getString(R.string.backup_import_settings), true, on -> settings = on);
        d.button(R.string.opt_cancel, () -> forget(f)).button(R.string.backup_import_go, this::restore).needsToggle();
        d.setOnCancelListener(x -> forget(f));
        a.showHeld(d);
    }

    void bringBack(String id) {
        a.withProgress(R.string.backup_importing, () -> withFound(() -> {
            looks = numbers.incrementAndGet();
            final String[] r = Native.backupReadKept(id);
            return r[0].isEmpty() ? restore(SAVE, false) : new String[] {r[0]};
        }), (now, r) -> now.backup.restored(r, SAVE, false));
    }

    private void restore() {
        final boolean all = settings;
        final int parts = chosen() & (SAVE | STATES);
        a.withProgress(R.string.backup_importing, () -> withFound(() -> restore(parts, all)), (now, r) -> now.backup.restored(r, parts, all));
    }

    /** with FOUND */
    private String[] restore(int parts, boolean all) throws IOException {
        final File own = all ? settingsNow() : null;
        final String[] r;
        try {
            r = Native.backupRestore(parts, own == null ? null : own.getPath());
        } finally {
            delete(own);
        }
        if (r[0].isEmpty()) r[0] = Native.backupSettle();
        return r;
    }

    private void restored(String[] r, int parts, boolean all) {
        if (r != null && r[0].equals("restore_not_ended")) {
            askRestart(a.getString(R.string.restore_not_ended));
            return;
        }
        if (r == null || !r[0].isEmpty()) {
            failed(r == null ? null : r[0]);
            return;
        }
        List<String> done = new ArrayList<>();
        if (all) done.add(a.getString(R.string.backup_imported_settings));
        if ((parts & SAVE) != 0) done.add(a.getString(R.string.backup_imported_save));
        if ((parts & STATES) != 0) {
            if (r.length == 1) done.add(a.getString(R.string.backup_imported_states));
            for (int i = 1; i < r.length; i++) {
                final Integer why = TEXTS.get(r[i]);
                if (why != null) done.add(a.getString(why));
            }
        }
        if (!all && (parts & SAVE) == 0) {
            tell(TextUtils.join("\n", done));
            return;
        }
        done.add(a.getString(R.string.backup_restarts));
        askRestart(TextUtils.join("\n", done));
    }

    private void askRestart(String why) {
        a.ask(now -> new GameDialog(now).title(R.string.backup_title).message(why).cancelable(false).button(R.string.res_restart_now, now::restartFresh).show());
    }
}
