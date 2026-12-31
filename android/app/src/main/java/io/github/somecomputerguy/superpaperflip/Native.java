package io.github.somecomputerguy.superpaperflip;

import android.view.Surface;

/** The app's native library; what each call does: runtime/src/android/jni_main.cpp */
final class Native {
    private Native() {}

    static native void init(String workDir, String saveDir, String cacheDir, String codeDir);
    static native void setCrashInfo(String section, String text);
    static native String buildCommit();
    static native String licenses();

    static native String openGame(String path, String language);
    static native String gameVersion();
    static native String unpackedGame();
    static native boolean isPrepared();
    static native boolean isComplete();
    static native void tryPicturesAgain();
    static native boolean drawsPictures();
    static native String prepare();
    static native int prepared();
    static native void cancelPreparing();

    // songs of the opened game, by number (runtime/src/setup_songs.h)
    static native int songAfter(int song);
    static native long openSong(int song, long at, long[] info);  // info: frames a second, frames in all
    static native int readSong(long stream, short[] pairs);
    static native void closeSong(long stream);

    static native byte[] menuSound(int which);  // as a WAV file; empty: there is none

    // the picture behind the pages and the menu, and the one on the second screen (PageScene)
    static native int scene();
    static native boolean secondScene();
    static native void picturesDone();
    static native boolean sceneFailed();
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
    static native void setPaused(boolean on);
    static native void saveCaches();  // waits for it: Android may end the app at any time once it is left
    static native boolean saving();
    static final int RUMBLES = 1, SCENE_HINT = 2, SCENE_FAST = 4, SLOW = 8;
    static native boolean inRoom();  // toTitle() works
    static native void toTitle();
    static native int waitForNews(int known);  // until what the game wants to show beside its picture is something else
    static native String gpuDriver();         // name and version of the one that runs, "" before the game starts
    static native boolean gpuDriverFailed();  // the chosen one could not be loaded: the system's runs

    // save states: slots 1 to 5 are the player's, 6 and 7 the automatic ones, 8 the last session, 9 the shortcut's, 10 the moment before that was loaded (runtime/src/states.h)
    static native void saveState(int slot);
    static native void loadState(int slot);  // the player's shortcut: the moment before is saved, too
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
    static native void saveOnLeave();
    static final int NEXT_CHARACTER = 1, NEXT_PIXL = 2;  // for "switch"
    static native void setOption(String name, int value);
    static native String[] items();
    static native String[] soundTexts();
    static native boolean giveItem(int number);
    static native float[] perfStats();  // fps, ms, longest ms, pictures shown per second, 0, frames and seconds since the start, width, height
    static native boolean vsyncMatters();
    static native void stop();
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
}
