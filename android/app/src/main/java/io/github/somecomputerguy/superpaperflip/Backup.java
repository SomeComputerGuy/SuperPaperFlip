package io.github.somecomputerguy.superpaperflip;

import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.content.SharedPreferences;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.DocumentsContract;
import android.text.TextUtils;
import android.util.Log;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileNotFoundException;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Date;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Properties;
import java.util.Set;
import java.util.concurrent.Callable;

/** Back up and Restore, and the saves from before: the dialogs and the settings. The files are read and written in runtime/src/backup.h. */
final class Backup {
    static final int CREATE = 5, FILES = 6, FOLDER = 7;
    private static final String TAG = "superpaperflip";
    // not of use on another device, or not the player's
    private static final Set<String> STAYS = Set.of(MainActivity.GAME, MainActivity.GAME_NAME, "crash_seen_ms", "exit_seen_ms", "crash_shared", "phone_gl_version", "gpu_driver",
            "start_skip", "start_trying", Updater.AUTO, Updater.WAIT, Updater.FAILED, Updater.SKIPPED);
    private static final Map<String, Integer> TEXTS = Map.ofEntries(Map.entry("files_not_written", R.string.files_not_written), Map.entry("backup_unreadable", R.string.backup_unreadable),
            Map.entry("backup_damaged", R.string.backup_damaged), Map.entry("restore_unreadable", R.string.restore_unreadable), Map.entry("backup_nothing_files", R.string.backup_nothing_files),
            Map.entry("backup_nothing_folder", R.string.backup_nothing_folder), Map.entry("backup_wii_key", R.string.backup_wii_key),
            Map.entry("backup_wii_wrong_key", R.string.backup_wii_wrong_key), Map.entry("backup_states_other_app", R.string.backup_states_other_app),
            Map.entry("backup_states_other_edition", R.string.backup_states_other_edition), Map.entry("backup_states_damaged", R.string.backup_states_damaged));

    private final MainActivity a;
    private boolean save, states, settings;  // what the file that is being chosen gets

    Backup(MainActivity a) { this.a = a; }

    // ---- to a file

    void make() {
        final int there = Native.backupThere();
        save = (there & 1) != 0;
        states = (there & 2) != 0;
        settings = true;
        GameDialog d = new GameDialog(a).title(R.string.opt_export);
        if (save) d.toggle(a.getString(R.string.backup_save), true, on -> save = on);
        if (states) d.toggle(a.getString(R.string.backup_states, Math.round(Native.backupStatesSize() / 1048576.0)), true, on -> states = on);
        d.toggle(a.getString(R.string.backup_settings), true, on -> settings = on);
        d.button(R.string.opt_cancel, null).button(R.string.backup_save_file, this::pickNew).needsToggle().show();
    }

    private String fileName() {
        String what = (save ? 1 : 0) + (states ? 1 : 0) + (settings ? 1 : 0) > 1 ? ""
                : a.getString(save ? R.string.backup_name_save : states ? R.string.backup_name_states : R.string.backup_name_settings) + "-";
        return ("SuperPaperFlip-" + what + new SimpleDateFormat("yyyy-MM-dd-HH.mm", Locale.ROOT).format(new Date()) + ".zip")
                .replaceAll("[\\\\/:*?\"<>|\\p{Cntrl}]", "").replace(' ', '-');
    }

    private void pickNew() {
        if (pick(new Intent(Intent.ACTION_CREATE_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("application/zip").putExtra(Intent.EXTRA_TITLE, fileName()), CREATE)) return;
        a.pickFile(R.string.folder_choose, null, folder -> {
            final String name = fileName();
            File to = new File(folder, name);
            for (int i = 2; to.exists(); i++) to = new File(folder, name.replace(".zip", "-" + i + ".zip"));
            write(Uri.fromFile(to));
        });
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

    private void write(Uri to) {
        final int parts = (save ? 1 : 0) | (states ? 2 : 0);
        final boolean all = settings;
        a.withProgress(R.string.backup_exporting, () -> {
            File own = null;
            String error = "files_not_written";
            try {
                if (all) {
                    own = new File(a.getCacheDir(), "settings.properties");
                    try (OutputStream out = new FileOutputStream(own)) {
                        settings(a.prefs).store(out, null);
                    }
                }
                try (ParcelFileDescriptor f = "file".equals(to.getScheme())
                        ? ParcelFileDescriptor.open(new File(to.getPath()), ParcelFileDescriptor.MODE_WRITE_ONLY | ParcelFileDescriptor.MODE_CREATE | ParcelFileDescriptor.MODE_TRUNCATE)
                        : a.getContentResolver().openFileDescriptor(to, "wt")) {
                    if (f != null) error = Native.backupWrite(f.getFd(), parts, own == null ? null : own.getPath());
                }
            } catch (IOException | RuntimeException e) {
                Log.w(TAG, "backup", e);
                error = "files_not_written";
            }
            if (own != null && !own.delete()) Log.w(TAG, "not deleted: " + own);
            if (!error.isEmpty()) remove(to);  // no half backup stays behind
            return error;
        }, error -> {
            if (error == null || !error.isEmpty()) failed(error);
            else tell(a.getString(R.string.backup_exported, MainActivity.fileName(a, to)));
        });
    }

    private void remove(Uri file) {
        try {
            if ("file".equals(file.getScheme()) ? !new File(file.getPath()).delete() : !DocumentsContract.deleteDocument(a.getContentResolver(), file)) Log.w(TAG, "a part of a backup stays");
        } catch (FileNotFoundException | RuntimeException e) {
            Log.w(TAG, "a part of a backup stays", e);
        }
    }

    private void tell(String text) { new GameDialog(a).title(R.string.backup_title).message(text).button(R.string.opt_ok, null).show(); }

    private void failed(String error) {
        final Integer text = TEXTS.get(error == null ? "files_not_written" : error);
        final String words = a.getString(text == null ? R.string.files_not_written : text);
        // these are sentences of their own
        tell(error != null && (error.startsWith("backup_nothing") || error.startsWith("backup_wii")) ? words : a.getString(R.string.backup_failed, words));
    }

    // ---- the settings, each with its type

    static boolean stays(String key) { return STAYS.contains(key); }

    static Properties settings(SharedPreferences prefs) {
        Properties p = new Properties();
        for (Map.Entry<String, ?> e : prefs.getAll().entrySet()) {
            final Object v = e.getValue();
            final String type = v instanceof String ? "s:" : v instanceof Boolean ? "b:" : v instanceof Integer ? "i:" : null;
            if (type != null && !STAYS.contains(e.getKey())) p.setProperty(e.getKey(), type + v);
        }
        return p;
    }

    private static boolean use(File file, SharedPreferences prefs) {
        Properties p = new Properties();
        try (InputStream in = new FileInputStream(file)) {
            p.load(in);
        } catch (IOException | IllegalArgumentException e) {
            Log.w(TAG, "settings", e);
            return false;
        }
        return use(p, prefs);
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
            final Class<?> type = v.startsWith("s:") ? String.class : v.startsWith("b:") ? Boolean.class : v.startsWith("i:") ? Integer.class : null;
            final Object own = now.get(k);
            if (type == null || STAYS.contains(k) || (own != null && !type.isInstance(own))) continue;
            if (type == String.class) to.putString(k, value);
            else if (type == Boolean.class) to.putBoolean(k, value.equals("true"));
            else
                try {
                    to.putInt(k, Integer.parseInt(value));
                } catch (NumberFormatException e) {
                    Log.w(TAG, "a setting that is no number: " + k);
                }
        }
        return to;
    }

    // ---- from files, from Dolphin, from before

    private static final class Found {
        final String error, slots, damaged, other;
        final boolean save, settings;

        Found(String[] f) {
            error = f[0];
            save = !f[1].isEmpty();
            slots = f[2];
            settings = !f[3].isEmpty();
            damaged = f[4];
            other = f[5];
        }
    }

    void chooseFiles() {
        new GameDialog(a).title(R.string.opt_import).message(a.getString(R.string.backup_import_how) + (a.hasPicker() ? " " + a.getString(R.string.backup_import_more) : ""))
                .button(R.string.opt_cancel, null).button(R.string.backup_choose_files, () -> {
                    if (pick(new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*").putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true), FILES)) return;
                    a.pickFile(R.string.backup_choose_files, new String[] {".zip", "wiimario00", "wiimario01", "wiimario02", "wiimario03", "data.bin", ".state"}, file -> {
                        // the key lies beside it
                        if (file.getName().equalsIgnoreCase("data.bin")) look(() -> Native.backupReadFolder(file.getParent()));
                        else read(List.of(Uri.fromFile(file)));
                    });
                }).show();
    }

    void chooseFolder() {
        if (!pick(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), FOLDER)) a.pickFile(R.string.backup_dolphin, null, folder -> look(() -> Native.backupReadFolder(folder.getPath())));
    }

    boolean back(int request, boolean ok, Intent data) {
        if (request != CREATE && request != FILES && request != FOLDER) return false;
        if (!ok || data == null) return true;
        final Uri one = data.getData();
        if (request == FILES && data.getClipData() != null) {
            List<Uri> all = new ArrayList<>();
            for (int i = 0; i < data.getClipData().getItemCount(); i++) all.add(data.getClipData().getItemAt(i).getUri());
            read(all);
        } else if (one == null) return true;
        else if (request == CREATE) write(one);
        else if (request == FILES) read(List.of(one));
        else look(() -> {
            final File copy = new File(a.getCacheDir(), "dolphin");
            SaveFolder.clear(copy);
            try {
                SaveFolder.copy(a.getContentResolver(), one, copy);
                return Native.backupReadFolder(copy.getPath());
            } finally {
                SaveFolder.clear(copy);
            }
        });
        return true;
    }

    private void read(List<Uri> files) {
        look(() -> {
            List<ParcelFileDescriptor> open = new ArrayList<>();
            try {
                String[] names = new String[files.size()];
                int[] numbers = new int[files.size()];
                for (int i = 0; i < names.length; i++) {
                    final ParcelFileDescriptor f = a.getContentResolver().openFileDescriptor(files.get(i), "r");
                    if (f == null) throw new FileNotFoundException(files.get(i).toString());
                    open.add(f);
                    names[i] = MainActivity.fileName(a, files.get(i));
                    numbers[i] = f.getFd();
                }
                return Native.backupRead(names, numbers);
            } finally {
                for (ParcelFileDescriptor f : open) f.close();
            }
        });
    }

    private void look(Callable<String[]> work) {
        a.withProgress(R.string.backup_scanning, work, r -> {
            if (r == null) failed("backup_damaged");
            else if (!r[0].isEmpty()) failed(r[0]);
            else choose(new Found(r));
        });
    }

    private void choose(Found f) {
        final boolean has = (Native.backupThere() & 1) != 0, saveAlone = f.slots.isEmpty() && !f.settings;
        save = f.save && (!has || saveAlone);
        states = !f.slots.isEmpty();
        settings = f.settings;
        String about = "";
        if (f.save && !f.other.isEmpty()) about += a.getString(R.string.backup_other_region, a.region(f.other), a.region(Native.gameVersion())) + "\n\n";
        if (!f.damaged.isEmpty()) about += a.getString(R.string.backup_file_damaged, f.damaged) + "\n\n";
        if (f.save || f.settings) about += a.getString(R.string.backup_import_note);
        GameDialog d = new GameDialog(a).title(R.string.backup_import_title);
        if (!about.isEmpty()) d.message(about.trim());
        if (f.save) d.toggle(a.getString(has ? R.string.backup_import_save : R.string.backup_save), save, on -> save = on);
        if (states) d.toggle(a.getString(R.string.backup_import_states, f.slots), true, on -> states = on);
        if (f.settings) d.toggle(a.getString(R.string.backup_import_settings), true, on -> settings = on);
        d.button(R.string.opt_cancel, Native::backupForget).button(R.string.backup_import_go, this::restore).needsToggle();
        d.setOnCancelListener(x -> Native.backupForget());
        d.show();
    }

    void bringBack(String id) {
        a.withProgress(R.string.backup_scanning, () -> Native.backupReadKept(id), r -> {
            if (r == null || !r[0].isEmpty()) {
                failed(r == null ? null : r[0]);
                return;
            }
            save = true;
            states = settings = false;
            restore();
        });
    }

    private void restore() {
        final boolean restarts = save || settings, all = settings;
        final int parts = (save ? 1 : 0) | (states ? 2 : 0);
        a.withProgress(R.string.backup_importing, () -> {
            String[] r = Native.backupRestore(parts);
            if (r[0].isEmpty() && all && !use(new File(Native.backupSettings()), a.prefs)) r[0] = "files_not_written";
            final String end = Native.backupSettle(r[0].isEmpty());
            if (r[0].isEmpty()) r[0] = end;
            return r;
        }, r -> {
            if (r == null || !r[0].isEmpty()) {
                failed(r == null ? null : r[0]);
                return;
            }
            List<String> done = new ArrayList<>();
            if (all) done.add(a.getString(R.string.backup_imported_settings));
            if ((parts & 1) != 0) done.add(a.getString(R.string.backup_imported_save));
            if ((parts & 2) != 0) {
                if (r.length == 1) done.add(a.getString(R.string.backup_imported_states));
                for (int i = 1; i < r.length; i++) {
                    final Integer why = TEXTS.get(r[i]);
                    if (why != null) done.add(a.getString(why));
                }
            }
            if (!restarts) {
                tell(TextUtils.join("\n", done));
                return;
            }
            done.add(a.getString(R.string.backup_restarts));
            new GameDialog(a).title(R.string.backup_title).message(TextUtils.join("\n", done)).cancelable(false).button(R.string.res_restart_now, a::restartFresh).show();
        });
    }
}
