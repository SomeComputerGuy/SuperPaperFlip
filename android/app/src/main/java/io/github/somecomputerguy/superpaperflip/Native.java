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

    /** What the second screen shows now (runtime/src/hud/plan.h), one of PAGE_*: the only place that decides it. NONE: it has no window. It fades by `seconds`. */
    static native int secondPage(boolean there, boolean onTv, boolean front, boolean menu, float seconds, float[] look, int[] values);
    /** The map of the room for the level's page (runtime/src/hud/map.h), after secondPage(). Returns how many pictures are in `sprites`, SPRITE numbers each: which, x, y, width, height, how strong, how many it stands for. */
    static native int secondMap(int w, int h, float unit, int colour, float seconds, float[] sprites);
    static native java.nio.ByteBuffer secondPicture(int sprite, int[] size);
    static final int SPRITE = 7;
    static final int PAGE_NONE = 0, PAGE_BLACK = 1, PAGE_TITLE = 2, PAGE_LEVEL = 3;
    static final int BLACK = 0, DIM = 1, SECOND_LOOK = 2;  // of `look`: how far it is covered by black, and how far it is at half its brightness
    static final int CHAPTER = 0, PART = 1, HP = 2, MOST_HP = 3, SCORE = 4, NEXT_SCORE = 5, COINS = 6, SECOND_VALUES = 7;  // of `values`; chapter 0: none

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
    static native String gpuDriver();         // name and version of the one that runs, "" before the game starts
    static native boolean gpuDriverFailed();  // the chosen one could not be loaded: the system's runs

    // save states: slots 1 to 5 are the player's, 6 and 7 the automatic ones, 8 the last session (runtime/src/states.h)
    static native void saveState(int slot);
    static native void loadState(int slot);
    static native boolean removeState(int slot);
    static native String[] stateInfo(int slot);  // "1": used, "1": can be loaded, seconds since 1970, place, picture
    static native int savesNotWritten();         // how often a save file of the game could not be written
    static native int[] stateResult();           // number of the result, slot, one of MainActivity.STATE_RESULTS
    static native boolean statesWorking();
    static native void holdStart(boolean on);
    static native boolean waitsAtStart();
    static native int newestState();
    static native void saveOnLeave();
    static native void setOption(String name, int value);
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
    static native void setPad(int buttons, float lx, float ly, float rx, float ry, boolean oneStick);
    static native void setTouchButtons(int held);
    static native void setPointer(boolean down, float x, float y);
    /** turning: null without a gyroscope */
    static native void setMotion(float[] turning, float[] acceleration, float seconds);
    static native void noMotion();
    static native float[] touchPlaces();
    static native String[] touchLabels();
}
