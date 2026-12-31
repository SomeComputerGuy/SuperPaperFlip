package io.github.somecomputerguy.superpaperflip;

import android.content.ContentResolver;
import android.database.Cursor;
import android.net.Uri;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;
import android.util.Log;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayDeque;
import java.util.Locale;

/** The save files in a folder that another app shows (Dolphin's own among them), copied with the folders they are in: those say for which game they are. */
final class SaveFolder {
    private static final int MOST_FOLDERS = 4000, MOST_FILES = 200;
    private static final long LARGEST = 1 << 20;

    private SaveFolder() {}

    private static boolean wanted(String name) {
        final String n = name.toLowerCase(Locale.ROOT);
        return n.matches("wiimario0[0-3]|banner\\.bin|data\\.bin") || n.contains("key");
    }

    static void copy(ContentResolver from, Uri tree, File to) throws IOException {
        ArrayDeque<String[]> open = new ArrayDeque<>();  // a folder, and where its files go
        open.add(new String[] {DocumentsContract.getTreeDocumentId(tree), to.getPath()});
        for (int folders = 0, files = 0; !open.isEmpty() && folders < MOST_FOLDERS; folders++) {
            final String[] at = open.remove();
            try (Cursor c = from.query(DocumentsContract.buildChildDocumentsUriUsingTree(tree, at[0]),
                    new String[] {Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME, Document.COLUMN_MIME_TYPE, Document.COLUMN_LAST_MODIFIED, Document.COLUMN_SIZE}, null, null, null)) {
                while (c != null && c.moveToNext()) {
                    if (c.getString(0) == null || c.getString(1) == null) continue;
                    final String name = c.getString(1).replaceAll("[^A-Za-z0-9._ -]", "_");
                    if (name.equals(".") || name.equals("..")) continue;
                    final File file = new File(at[1], name);
                    if (Document.MIME_TYPE_DIR.equals(c.getString(2))) {
                        open.add(new String[] {c.getString(0), file.getPath()});
                        continue;
                    }
                    if (!wanted(name) || c.getLong(4) > LARGEST || ++files > MOST_FILES) continue;
                    if (!file.getParentFile().isDirectory() && !file.getParentFile().mkdirs()) throw new IOException("no folder for the copy");
                    try (InputStream in = from.openInputStream(DocumentsContract.buildDocumentUriUsingTree(tree, c.getString(0))); OutputStream out = new FileOutputStream(file)) {
                        if (in != null) android.os.FileUtils.copy(in, out);
                    }
                    if (c.getLong(3) > 0 && !file.setLastModified(c.getLong(3))) Log.w("superpaperflip", "the time of a save file is lost");
                }
            } catch (RuntimeException e) {
                Log.w("superpaperflip", "a folder cannot be read", e);  // the others may
            }
        }
    }

    static void clear(File folder) {
        final File[] in = folder.listFiles();
        if (in != null) for (File f : in) clear(f);
        if (folder.exists() && !folder.delete()) Log.w("superpaperflip", "not deleted: " + folder);
    }
}
