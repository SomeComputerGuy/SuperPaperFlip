package io.github.somecomputerguy.superpaperflip;

import android.content.ContentResolver;
import android.database.Cursor;
import android.net.Uri;
import android.os.CancellationSignal;
import android.os.OperationCanceledException;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;
import android.util.Log;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayDeque;
import java.util.HashSet;
import java.util.Locale;
import java.util.Set;

/** The save files in a folder that another app shows (Dolphin's own among them), copied with the folders they are in: those say for which game they are. */
final class SaveFolder {
    private static final int MOST_FOLDERS = 4000, MOST_SAVES = 200, MOST_KEYS = 200;
    private static final long LARGEST = 1 << 20;

    private SaveFolder() {}

    private static boolean save(String name) { return name.toLowerCase(Locale.ROOT).matches("wiimario0[0-3]|banner\\.bin|data\\.bin"); }

    /** the key of a Wii, which opens its data.bin */
    private static boolean key(String name) { return name.toLowerCase(Locale.ROOT).contains("key"); }

    /** A folder has the name of the game in its path, and the chosen one may be far below that: the end of its own path comes first in the copy. */
    private static File top(File to, String id) {
        final String[] path = id.split("[/:]");
        for (int i = Math.max(0, path.length - 4); i < path.length; i++) {
            final String name = plain(path[i]);
            if (!name.isEmpty() && !name.equals(".") && !name.equals("..")) to = new File(to, name.substring(0, Math.min(name.length(), 100)));
        }
        return to;
    }

    private static String plain(String name) { return name.replaceAll("[^A-Za-z0-9._ -]", "_"); }

    /** Ends soon once it is `unwanted`. A save that cannot be read is an empty file in the copy. false: a folder could not be read. */
    static boolean copy(ContentResolver from, Uri tree, File to, CancellationSignal unwanted) throws IOException {
        ArrayDeque<String[]> open = new ArrayDeque<>();  // a folder, and where its files go
        final String top = DocumentsContract.getTreeDocumentId(tree);
        open.add(new String[] {top, top(to, top).getPath()});
        final Set<String> taken = new HashSet<>();
        boolean whole = true;
        final byte[] all = new byte[(int) LARGEST + 1];
        int folders = 0, saves = 0, keys = 0;
        for (; !open.isEmpty() && folders < MOST_FOLDERS && !unwanted.isCanceled(); folders++) {
            final String[] at = open.remove();
            try (Cursor c = from.query(DocumentsContract.buildChildDocumentsUriUsingTree(tree, at[0]),
                    new String[] {Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME, Document.COLUMN_MIME_TYPE, Document.COLUMN_LAST_MODIFIED, Document.COLUMN_SIZE}, null, null, null, unwanted)) {
                if (c == null) throw new IllegalStateException("no list");
                while (!unwanted.isCanceled() && c.moveToNext()) {
                    if (c.getString(0) == null || c.getString(1) == null) continue;
                    final String name = plain(c.getString(1));
                    if (name.equals(".") || name.equals("..")) continue;
                    File file = new File(at[1], name);
                    for (int n = 2; !taken.add(file.getPath()); n++) file = new File(new File(at[1], String.valueOf(n)), name);  // two names can be one when they are plain
                    if (Document.MIME_TYPE_DIR.equals(c.getString(2))) {
                        open.add(new String[] {c.getString(0), file.getPath()});
                        continue;
                    }
                    final boolean save = save(name);
                    if (!save && !key(name) || c.getLong(4) > LARGEST || (save ? ++saves > MOST_SAVES : ++keys > MOST_KEYS)) continue;
                    if (!file.getParentFile().isDirectory() && !file.getParentFile().mkdirs()) throw new IOException("no folder for the copy");
                    int size = 0;
                    try (InputStream in = from.openInputStream(DocumentsContract.buildDocumentUriUsingTree(tree, c.getString(0)))) {
                        if (in == null) throw new IOException("no stream");
                        for (int n; size < all.length && (n = in.read(all, size, all.length - size)) > 0; ) size += n;
                    } catch (IOException | RuntimeException e) {
                        Log.w("superpaperflip", "a file cannot be read: " + CrashReport.kind(e));  // the others may
                        if (!save) continue;
                        size = 0;
                    }
                    if (size > LARGEST) continue;
                    try (OutputStream out = new FileOutputStream(file)) {
                        out.write(all, 0, size);
                    }
                    if (c.getLong(3) > 0 && !file.setLastModified(c.getLong(3))) Log.w("superpaperflip", "the time of a save file is lost");
                }
            } catch (OperationCanceledException e) {
                return true;
            } catch (RuntimeException e) {
                Log.w("superpaperflip", "a folder cannot be read: " + CrashReport.kind(e));  // the others may
                whole = false;
            }
        }
        if (!unwanted.isCanceled() && (!open.isEmpty() || saves > MOST_SAVES || keys > MOST_KEYS)) Log.w("superpaperflip", "not all was looked at: " + folders + " folders, " + saves + " files of saves, " + keys + " of keys");
        return whole;
    }

    static void clear(File folder) {
        final File[] in = folder.listFiles();
        if (in != null) for (File f : in) clear(f);
        if (folder.exists() && !folder.delete()) Log.w("superpaperflip", "a part of the copy is not deleted");
    }
}
