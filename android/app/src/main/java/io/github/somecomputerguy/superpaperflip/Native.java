package io.github.somecomputerguy.superpaperflip;

import android.view.Surface;

/** The app's native library; what each call does: runtime/src/android/jni_main.cpp */
final class Native {
    private Native() {}

    static native void init(String workDir, String saveDir, String statesDir, String cacheDir, String codeDir);
    static native void useFolders(String saveDir, String statesDir);  // before the game starts
    static native void setCrashInfo(String section, String text);
    static native String buildCommit();
    static native String licenses();

    static native void stopOpening(boolean on);  // openGame() ends soon; false before the next one
    static native long[] unpacked();             // bytes read of an archive, of; 0, 0: none is unpacked
    static native String openGame(String path, String language);  // null: it is open; else why not, see MainActivity.notOpened()
    // after openGame() said "game_changed": the number of the changed program ("" after an original one was opened); openGame() opens it after acceptGame() with that
    static native String changedGame();
    static native void acceptGame(String program);
    static native boolean keepSave();  // the opened game's, as it is now, among the earlier saves; false: it could not be written
    static native String gameVersion();
    static native String unpackedGame();
    static native boolean isPrepared();
    static native boolean isComplete();
    static native boolean tryPicturesAgain();
    static native boolean drawsPictures();
    static native String prepare();
    static native int prepared();
    static native void cancelPreparing();

    static native int newCheck();                              // the number for checkGame(); before its work starts
    static native String[] checkGame(String path, int check);  // "1" if it is whole, "1" with checksums, the damaged part, and why it can't be opened, as openGame() says it
    static native int checked();                               // of 100
    static native void stopCheck();                            // the newest one ends soon, also if it has not begun

    // folders of the player's own (runtime/src/folders.h): `file` is the list of them, `base` the app's folder
    static native void foldersStart(String file, String base);
    static native void foldersGiveUp();                            // all that are not in `base` count as not there from now on
    static native int folderFit(String file, String base, int kind, String to);
    static native boolean folderUse(String file, String base, int kind, String to);
    static native boolean folderCopyLater(String file, String base, int kind, String to);
    static native long[] folderCopyNow(String file, String base);  // the result, bytes needed, bytes free
    static native long[] folderProgress();                         // bytes done, of
    static native void folderStop(boolean on);                     // folderCopyNow() ends soon; false before the next one
    static native String[] foldersOld(String file, String base);   // kind, "+" if newer, path
    static native boolean folderDropOld(String file, String base, int kind, String at);
    static native boolean folderDeleteLater(String file, String base, int kind);  // the files in use, at the next start
    static native boolean foldersDelete(String file, String base);                // what is to be deleted at this start
    static native String folderBase(int kind, String chosen);
    static native boolean folderHolds(int kind, String at);
    static native long folderSize(int kind, String at);
    static native long folderChanged(int kind, String at);         // seconds since 1970
    static native boolean folderWrite(String at, byte[] contents);

    // backups (runtime/src/backup.h); parts: 1 the game's save, 2 the save states. Errors are names of texts, "" is none.
    static native String finishRestore();
    static native int backupThere();
    static native long backupStatesSize();
    static native String backupWrite(int file, int parts, String settings);
    static native String[] backupRead(String[] names, int[] files, int look);  // what each of them returns: Backup.Found
    static native String[] backupReadFolder(String folder, int look);
    static native String[] backupReadKept(String id);
    static native String backupWriteTo(String path, int parts, String settings, String note);  // a file by its path; `note` names it until it is whole
    static native void backupRemoveUnfinished(String note);
    static native boolean backupHasRoom(int file, long size);       // in place of what is in it
    static native boolean backupCopyOver(int whole, int file);
    static native String[] backupRestore(int parts, String settings);  // the error, then why some save states stay out; `settings`: a file with those in use, if they are restored
    static native String backupSettle();  // makes it so
    static native void backupStop(int look);  // backupRead() and backupReadFolder() with this number or a lower one end soon
    static native void backupForget();
    static native String[] backupKept();  // for each: its name, when it was saved, "1" for a whole save, its files as "file:level:minutes played"
    static native int freeFile();  // 1 to 4, the first of the game's files without a save; 0: there is none

    // songs of the opened game, by number (runtime/src/setup_songs.h)
    static native int songAfter(int song);
    static native int songStep(int song, boolean forward, long played);  // the song that R or L leads to
    static native long openSong(int song, long at, long[] info);  // info: frames a second, frames in all
    static native int readSong(long stream, short[] pairs);
    static native void closeSong(long stream);

    static native byte[] menuSound(int which);  // as a WAV file; empty: there is none

    // the picture behind the pages and the menu, and the one on the second screen (PageScene)
    static native int scene();
    static native boolean secondScene();
    static native void picturesDone();
    static native boolean sceneFailed();

    /** What the second screen shows now (runtime/src/hud/plan.h), one of PAGE_*: the only place that decides it. NONE: it has no window. It fades by `seconds`. */
    static native int secondPage(boolean there, boolean dark, boolean onTv, boolean front, boolean menu, float seconds, float[] look);
    /** What is on the level's page (runtime/src/hud/page.h), after secondPage(). Returns how many pieces there are, PIECE numbers each; none of them is in `pieces` if they don't fit. */
    static native int secondPieces(int w, int h, float seconds, float[] pieces);
    static native int overPieces(int w, int h, float seconds, float[] pieces);
    static native void overPage(boolean open, float seconds, float[] look);
    static final int GROUND = 0, OVER_PAGE = 1, OVER_LOOK = 2;
    static native void askMap(boolean open);
    static native boolean mapOpen();
    static native boolean mapAsked();
    static native void handPage(boolean on, String[] marks);
    static native int steerPage(int keys, float x, float y, float zoom, float seconds);
    static native java.nio.ByteBuffer secondPicture(int piece, int[] size);
    static native String secondText(int which);
    static native int secondTouch(int what, float x, float y, int fingers, float apart);
    static native void secondWheel(float steps, float x, float y);
    /** What is read aloud of the last secondPieces(): SPOKEN numbers each, as secondPieces(). */
    static native int secondSpoken(float[] spoken);
    static final int PIECE = 11, SPOKEN = 9;
    static final int PAGE_NONE = 0, PAGE_BLACK = 1, PAGE_TITLE = 2, PAGE_LEVEL = 3, PAGE_DARK = 4, PAGE_FILES = 5, PAGE_GAME = 6;
    /** Of `look`: how far it is covered by black, how far it is at half its brightness, the game's fade over it
     * (hud::Fade: shape, how far closed, its middle, 0xRRGGBB), and the two colours below the save files. */
    static final int BLACK = 0, DIM = 1, FADE = 2, FILES = 7, SECOND_LOOK = 9;
    static native java.nio.ByteBuffer fadeShape(int shape, int[] size);

    static native float placeScene(float w, float h, float side, float[] taken, float cardWide, float cardTall);
    static native void placeSecondScene(float w, float h);
    static native void placeMenuScene(float w, float h, float[] places);
    static native void changeMenuScene();
    static native int drawScene(int at, float seconds, float[] sprites);
    static native int drawFront(float[] sprites);
    static native int drawDash(float seconds, float x, float y, float wide, float[] sprites);
    static native void sceneCorners(int at, float[] places, float[] parts, int[] colours);
    static native int[] scenePicture(int at, int sprite);
    static native int[] sceneCross();
    static native int[] sceneGone(int at);
    static native int[] closeScene(int at);

    static native void start();
    static native int started();  // of 10000: what has to be there before the first picture
    static native boolean gameShown();
    static native void setSurface(Surface surface);
    static native void setSecondSurface(Surface surface);  // for the same picture on the second screen (PAGE_GAME)
    static native void setPaused(boolean on);
    static native void saveCaches();  // waits for it, a second at most: Android may end the app at any time once it is left
    static native boolean saving();
    static final int RUMBLES = 1, SCENE_HINT = 2, SCENE_FAST = 4, SLOW = 8, NONE_BETWEEN = 16, LOSSLESS_FAILED = 64;
    static native boolean discLost();            // the game's file can't be read: the game stands still until renewGame()
    static native String renewGame(String path); // "fd:" and the number of the file, opened again; null: the game goes on
    static native boolean inRoom();  // toTitle() works
    static native void toTitle();
    static native int waitForNews(int known);  // until what the game wants to show beside its picture is something else
    static native String gpuDriver();         // name and version of the one that runs, "" before the game starts
    static native String gpuName();
    static native boolean gpuDriverFailed();  // the chosen one could not be loaded: the system's runs

    // save states: slots 1 to 5 are the player's, 6 and 7 the automatic ones, 8 the last session, 9 the shortcut's, 10 the moment before that was loaded (runtime/src/states.h)
    static native void saveState(int slot);
    static native void loadState(int slot, boolean keep);  // keep: with the player's shortcut the moment before is saved, too
    static native boolean removeState(int slot);
    static native String[] stateInfo(int slot);  // "1": used, "1": can be loaded, seconds since 1970, place, picture
    static native String[] bestOptions();
    static native boolean bestStart(int[] now);  // false: the game does not stand still (yet)
    static native void bestStop();  // returns at once; RUNNING until the picture is as it was
    /** BestSettings: state, percent, seconds left, 1 when too little memory left something out, then a value for each option or KEEP. */
    static native int[] bestReport();
    static native int frameRate();  // that the game is to have
    static native int savesNotWritten();         // how often a save file of the game could not be written
    static native int[] stateResult();           // number of the result, slot, one of MainActivity.STATE_RESULTS
    static native boolean statesWorking();
    static native void holdStart(boolean on);
    static native boolean waitsAtStart();
    static native int newestState();
    static native boolean readsState();  // loadState() has not read the file yet; holdStart(false) gives it up then
    static native void saveOnLeave();
    static final int NEXT_CHARACTER = 1, NEXT_PIXL = 2;  // for "switch"
    static native void setOption(String name, int value);
    static native String[] items();
    static native String[] soundTexts();
    static native boolean giveItem(int number);
    static native float[] perfStats();  // fps, ms, longest ms, pictures shown per second, 0, frames and seconds since the start, width, height
    static native boolean vsyncMatters();
    static native boolean dynamicResolutionPossible();
    static native boolean moreThan60Possible();              // the game itself can draw them: not in a copy that was changed there
    static native String checkFrameGenDll(String path);        // null: a Lossless.dll that can be used
    static native boolean frameGenDllTested(String path);
    static native void setBetween(int times);                  // our own pictures in between, 0: none
    static native String betweenError();                       // why there are none, else ""
    static native String frameGenError();                      // why it did not start, else ""
    static native String tellFrameGenError();                  // the same once for each attempt
    static native boolean frameGenRiskyGpu();
    static native void setFrameGenRiskAccepted(boolean on);
    /** flow: how fine the motion is searched, 0.25 to 1; times: pictures shown for one of the game */
    static native void applyFrameGen(boolean on, String dll, boolean quality, float flow, int times, boolean keepsTexts);
    static native void stop();        // waits for a save that the game writes
    static native void endProcess();
    static native String reportInfo();

    static native String[] updateAddresses();
    static native boolean updateAllowed(String url);
    static native String updateTag(String page);
    static native boolean updateNoneYet(String page);
    static native boolean updateNewer(String version, String than);
    static native byte[] updateFind(byte[] json, String own, boolean pre);
    static native long updateAgainAt(long now, long retryAfter, long remaining, long reset);

    /** what is printed on the buttons for 2, 1 and A; empty: the game shows its own. `brand`: 0 plain letters, 1 Xbox, 2 PlayStation */
    static native void setButtonMarks(String two, String one, String flip, int brand);
    static native void setPad(int buttons, float lx, float ly, float rx, float ry, boolean oneStick, boolean keys);
    static native void setTouchButtons(int held);
    static native void setPointer(boolean down, float x, float y);
    /** turning: null without a gyroscope */
    static native void setMotion(float[] turning, float[] acceleration, float seconds);
    static native void noMotion();
    static native float[] touchPlaces();
    static native String[] touchLabels();

    // ---- called by the runtime
    static boolean takeSettings(String file) { return Backup.takeSettings(new java.io.File(file)); }
}
