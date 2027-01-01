package io.github.somecomputerguy.superpaperflip;

import android.content.Intent;
import android.net.Uri;
import android.os.Environment;
import android.os.storage.StorageManager;
import android.os.storage.StorageVolume;
import android.provider.DocumentsContract;
import android.provider.Settings;
import android.util.Log;

import java.io.File;
import java.util.List;
import java.util.concurrent.Callable;

/** The pages and questions about the folders of the player's own. */
final class FolderPage {
    static final int[] LABELS = {R.string.folder_save, R.string.opt_page_states, R.string.backup_import_settings};
    private static final long PAGE_AFTER_MS = 1000;

    private final MainActivity a;

    FolderPage(MainActivity a) { this.a = a; }

    private File standard(int kind) { return Folders.in(kind, CrashLogs.work(a)); }

    private File at(int kind) { return Folders.at(CrashLogs.work(a), kind); }

    String place(int kind) { return kind == Folders.SETTINGS && !Folders.custom(kind) ? a.getString(R.string.folder_in_app) : shown(at(kind)); }

    String shown(File f) { return FilePage.shown(a, f); }

    private String day(long at) {
        java.util.Locale l = a.getResources().getConfiguration().getLocales().get(0);
        return new java.text.SimpleDateFormat(android.text.format.DateFormat.getBestDateTimePattern(l, "yMMMdHHmm"), l).format(new java.util.Date(at));
    }

    private static long time(int kind, File f) { return kind == Folders.SETTINGS ? f.lastModified() : Native.folderChanged(kind, f.getPath()) * 1000; }

    /** what has to be read of the chosen place and the one in use; the times only if both hold files */
    private record Look(File to, File now, int fit, boolean there, boolean mine, long size, long changed, long changedNow) {}

    private Look look(int kind, File to) {
        final int fit = !to.equals(standard(kind)) && Folders.ofApp(a, to.getPath()) ? Folders.INSIDE : Folders.fit(a, kind, to);
        final boolean settings = kind == Folders.SETTINGS;
        final File now = !settings || Folders.custom(kind) ? at(kind) : new File(a.getDataDir(), "shared_prefs/settings.xml");
        if (fit != Folders.GOOD) return new Look(to, now, fit, false, false, 0, 0, 0);
        final boolean there = settings ? to.exists() : holds(kind, to), mine = settings || holds(kind, now);
        return new Look(to, now, fit, there, mine, there || settings ? 0 : Native.folderSize(kind, now.getPath()), there ? time(kind, to) : 0, there && mine ? time(kind, now) : 0);
    }

    private GameDialog both(Look l, String nowPlace, String more) {
        final long there = l.changed, here = l.changedNow;
        String a1 = day(there), b1 = day(here);
        if (there > here + 2000) a1 = a.getString(R.string.folder_newer, a1);
        if (here > there + 2000) b1 = a.getString(R.string.folder_newer, b1);
        return new GameDialog(a).title(R.string.folder_both_title).message(a.getString(R.string.folder_there, shown(l.to), a1, b1, nowPlace) + more)
                .button(R.string.opt_cancel, null).primary();
    }

    void changeTo(int kind, File to) { a.read(() -> look(kind, to), (now, l) -> now.folderPage.change(kind, l)); }

    private void tell(CharSequence text) { a.showHeld(new GameDialog(a).title(R.string.folders_title).message(text).button(R.string.opt_ok, null)); }

    private void tell(int text) { tell(a.getText(text)); }

    void show(int kind) {
        GameDialog d = new GameDialog(a).title(LABELS[kind]).button(R.string.opt_cancel, null)
                .message(a.getString(R.string.folder_now, place(kind)) + (Folders.custom(kind) ? "" : "\n\n" + a.getString(R.string.folder_uninstall))
                        + (kind == Folders.SETTINGS && Folders.custom(kind) ? "\n\n" + a.getString(R.string.folder_settings_info) : ""));
        if (Folders.custom(kind)) d.button(R.string.folder_usual, () -> toStandard(kind));
        d.button(R.string.folder_choose, () -> choose(kind)).show();
    }

    private void toStandard(int kind) {
        if (kind == Folders.SETTINGS)
            new GameDialog(a).title(R.string.folder_change_title).message(a.getString(R.string.folder_settings_back, shown(at(kind))))
                    .button(R.string.opt_cancel, null)
                    .button(R.string.folder_change, () -> changeSettings(() -> Folders.use(a, kind, standard(kind)))).show();
        else changeTo(kind, standard(kind));
    }

    private void choose(int kind) {
        if (Folders.allowed()) pick(kind);
        else new GameDialog(a).title(R.string.folder_allow_title).message(R.string.folder_allow_text)
                .button(R.string.opt_cancel, null)
                .button(R.string.folder_allow, () -> askAccess(kind)).show();
    }

    /** above a request's number: 0 is for none of them */
    private static int with(int kind) { return kind + 1 << MainActivity.WITH; }

    private void pick(int kind) {
        try {
            if (a.hasTreePicker()) {
                a.startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), MainActivity.PICK_FOLDER | with(kind));
                return;
            }
        } catch (android.content.ActivityNotFoundException e) {
            Log.w("superpaperflip", "no folder chooser", e);
        }
        a.pickPlace(R.string.folders_title, f -> back(true, kind, Uri.fromFile(f)));
    }

    void askAccess() { askAccess(-1); }

    private void askAccess(int kind) {
        if (!FilePage.openAccess(a, MainActivity.ALLOW_FOLDERS | with(kind), Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION)) tell(R.string.folder_no_access_page);
    }

    /** `kind`: -1 when access was asked for the folders in use */
    void back(boolean picked, int kind, Uri tree) {
        if (!picked) {
            if (kind < 0) {
                if (Folders.allowed()) tryAgain();
            } else if (Folders.allowed()) pick(kind);
            else tell(R.string.folder_not_allowed);
            return;
        }
        if (tree == null || kind < 0) return;
        File f = path(tree);
        if (f == null) {
            tell(R.string.folder_not_local);
            return;
        }
        a.read(() -> look(kind, Folders.in(kind, new File(Native.folderBase(kind, f.getPath())))), (now, l) -> now.folderPage.change(kind, l));
    }

    private File path(Uri tree) {
        if ("file".equals(tree.getScheme())) return new File(tree.getPath());
        String id = DocumentsContract.getTreeDocumentId(tree), from = tree.getAuthority();
        if ("com.android.providers.downloads.documents".equals(from)) {
            if (id.startsWith("raw:")) return new File(id.substring(4));
            return id.equals("downloads") ? Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS) : null;
        }
        int colon = id.indexOf(':');
        if (!"com.android.externalstorage.documents".equals(from) || colon < 0) return null;
        String volume = id.substring(0, colon), rest = id.substring(colon + 1);
        File top = null;
        if (volume.equals("primary")) top = Environment.getExternalStorageDirectory();
        else if (volume.equals("home")) top = Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOCUMENTS);
        else for (StorageVolume v : a.getSystemService(StorageManager.class).getStorageVolumes()) if (volume.equalsIgnoreCase(v.getUuid())) top = v.getDirectory();
        return top == null ? null : rest.isEmpty() ? top : new File(top, rest);
    }

    private static boolean holds(int kind, File f) { return Native.folderHolds(kind, f.getPath()); }

    private boolean fits(Look l) {
        if (l.fit == Folders.GOOD) return true;
        tell(l.fit == Folders.SAME ? a.getString(R.string.folder_same)
                : a.getString(l.fit == Folders.INSIDE ? R.string.folder_inside : R.string.folder_read_only, shown(l.to.getParentFile())));
        return false;
    }

    private GameDialog question(String words) {
        return new GameDialog(a).message(words + "\n\n" + a.getString(R.string.folder_restart)).button(R.string.opt_cancel, null);
    }

    private void use(int kind, File to) { changeAndRestart(() -> Folders.use(a, kind, to), R.string.folder_not_saved); }

    private void copyTo(int kind, File to) { changeAndRestart(() -> Folders.copyLater(a, kind, to), R.string.folder_not_saved); }

    private void changeAndRestart(Callable<Boolean> work, int failed) {
        a.change(work, (now, done) -> {
            if (Boolean.TRUE.equals(done)) now.restartFresh();
            else now.folderPage.tell(failed);
        });
    }

    /** They are at another place then. */
    private void changeSettings(Callable<Boolean> work) {
        a.change(() -> {
            final boolean done = work.call();
            if (done) Folders.load(a);
            return done;
        }, (now, done) -> {
            if (!Boolean.TRUE.equals(done)) now.folderPage.tell(R.string.folder_not_saved);
            now.folderMenu.run();
        });
    }

    private void change(int kind, Look l) {
        if (l == null || !fits(l)) return;
        final File to = l.to, now = l.now;
        if (kind == Folders.SETTINGS) {
            changeSettings(l);
            return;
        }
        final boolean there = l.there, mine = l.mine;
        String use = a.getString(R.string.folder_use, shown(to));
        if (!there && !mine) {
            a.showHeld(question(use).title(R.string.folder_change_title).button(R.string.folder_change, () -> use(kind, to)));
        } else if (!there) {
            long mb = (l.size + (1 << 20) - 1) >> 20;
            a.showHeld(question(use + "\n\n" + a.getString(R.string.folder_copied, String.valueOf(mb)) + " " + a.getString(R.string.folder_old_stay, shown(now)))
                    .title(R.string.folder_change_title).button(R.string.folder_change, () -> copyTo(kind, to)));
        } else if (!mine) {
            a.showHeld(question(a.getString(R.string.folder_there_only, shown(to), day(l.changed))).title(R.string.folder_change_title)
                    .button(R.string.folder_use_those, () -> use(kind, to)));
        } else {
            a.showHeld(both(l, shown(now), "\n\n" + a.getString(R.string.folder_restart))
                    .button(R.string.folder_use_those, () -> use(kind, to)).button(R.string.folder_copy_mine, () -> copyTo(kind, to)));
        }
    }

    private void changeSettings(Look l) {
        final File to = l.to;
        final Runnable mine = () -> changeSettings(() -> Folders.moveSettings(a, to));
        if (!l.there) {
            a.showHeld(new GameDialog(a).title(R.string.folder_change_title).message(a.getString(R.string.folder_use, shown(to)) + "\n\n" + a.getString(R.string.folder_settings_info))
                    .button(R.string.opt_cancel, null).button(R.string.folder_change, mine));
            return;
        }
        a.showHeld(both(l, place(Folders.SETTINGS), "")
                .button(R.string.folder_use_those, () -> changeAndRestart(() -> Folders.takeSettings(a, to), R.string.folder_settings_bad))
                .button(R.string.folder_copy_mine, mine));
    }

    void deleteOld(int kind, File old) {
        new GameDialog(a).title(R.string.folder_old_title).message(a.getString(R.string.folder_old_text, shown(old)))
                .button(R.string.opt_cancel, null)
                .button(R.string.delete_save_go, () -> a.withProgress(R.string.folder_deleting, () -> Folders.dropOld(a, kind, old), (now, deleted) -> {
                    now.folderMenu.run();
                    if (!Boolean.TRUE.equals(deleted)) now.folderPage.tell(R.string.folder_not_deleted);
                })).destructive().show();
    }

    CharSequence missingText(List<Integer> missing) {
        StringBuilder where = new StringBuilder();
        for (int kind : missing) where.append(where.length() == 0 ? "" : "\n").append(a.getString(LABELS[kind])).append(": ").append(shown(at(kind)));
        android.text.SpannableStringBuilder t = new android.text.SpannableStringBuilder(a.getString(Folders.allowed() ? R.string.folder_missing_title : R.string.folder_allow_title));
        t.setSpan(new android.text.style.StyleSpan(android.graphics.Typeface.BOLD), 0, t.length(), 0);
        t.setSpan(new android.text.style.RelativeSizeSpan(1.2f), 0, t.length(), 0);
        return t.append("\n\n").append(Folders.allowed() ? a.getString(R.string.folder_missing_text, where) : where + "\n\n" + a.getString(R.string.folder_missing_allow));
    }

    void tryAgain() {
        a.read(() -> Folders.missing(CrashLogs.work(a)), (now, missing) -> {
            if (missing == null) return;
            if (missing.isEmpty()) now.restartFresh();
            else now.showFoldersMissing(missing);
        });
    }

    void askStandard(List<Integer> missing) {
        String words = "";
        if (missing.contains(Folders.SAVE)) {
            File usual = standard(Folders.SAVE);
            words = (holds(Folders.SAVE, usual) ? a.getString(R.string.folder_missing_save, day(time(Folders.SAVE, usual))) : a.getString(R.string.folder_missing_no_save)) + "\n\n";
        }
        new GameDialog(a).title(R.string.folder_missing_sure).message(words + a.getString(R.string.folder_missing_back))
                .button(R.string.opt_back, null)
                .button(R.string.folder_usual, () -> changeAndRestart(() -> {
                    boolean ok = true;
                    for (int kind : missing) ok &= Folders.use(a, kind, standard(kind));
                    return ok;
                }, R.string.folder_not_saved)).show();
    }

    void copy(int kind) {
        if (WorkService.Work.running() == 0) Native.folderStop(false);
        if (WorkService.Work.start(a, WorkService.Work.COPY, () -> {
            long[] r = Folders.copyNow(a.getApplicationContext());
            if (r[0] == Folders.DONE || r[0] == Folders.STOPPED) return null;
            return (r[0] == Folders.NO_SPACE ? a.getString(R.string.space_text, mb(r[1]), mb(r[2]), mb(Math.max(0, r[1] - r[2])))
                    : a.getString(r[0] == Folders.NOT_WRITTEN ? R.string.folder_not_written : r[0] == Folders.NOT_NOTED ? R.string.folder_not_saved : R.string.folder_different)) + "\n\n" + a.getString(R.string.folder_failed_text, shown(at(kind)));
        })) a.getWindow().getDecorView().postDelayed(() -> {
            if (WorkService.Work.running() == WorkService.Work.COPY && !a.isDestroyed()) a.showWorkScreen(WorkService.Work.COPY);
        }, PAGE_AFTER_MS);
    }

    private static long mb(long bytes) { return (bytes + (1 << 20) - 1) >> 20; }

    void copied(String err) {
        MainActivity.placeFolders(a);
        if (err == null) {
            a.checkAndStart();
            return;
        }
        new GameDialog(a).title(R.string.folder_failed_title).message(err)
                .cancelable(false).button(R.string.opt_ok, a::checkAndStart).show();
    }
}
