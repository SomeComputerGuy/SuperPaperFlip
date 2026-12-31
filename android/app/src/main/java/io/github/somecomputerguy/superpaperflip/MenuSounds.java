package io.github.somecomputerguy.superpaperflip;

import android.media.AudioAttributes;
import android.media.SoundPool;

import java.io.File;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.file.Files;
import java.util.concurrent.Executor;
import java.util.concurrent.Executors;

/** The sounds of the game's own menu, read from the player's disc (runtime/src/menu_sounds.h). */
final class MenuSounds {
    static final int CURSOR = 0, DECIDE = 1, CANCEL = 2, TAB = 3, OPEN = 4, CLOSE = 5;
    private static final int COUNT = 6;

    private static SoundPool pool;
    private static final int[] ids = new int[COUNT];
    private static boolean started;
    private static int builtDb = -1, generation;

    // SoundPool may wait for the sound system
    private static final Executor PLAY = Executors.newSingleThreadExecutor(r -> new Thread(r, "menu-sound"));

    private MenuSounds() {}

    static synchronized void prepare(MainActivity a) {
        int db = MenuRules.boost(a.prefs.getInt("audio_boost_db", 0));
        if (started && builtDb != db) release();
        if (started) return;
        started = true;
        builtDb = db;
        int gen = generation;
        File cache = a.getCacheDir();
        new Thread(() -> {
            SoundPool p = new SoundPool.Builder().setMaxStreams(4).setAudioAttributes(new AudioAttributes.Builder()
                    .setUsage(AudioAttributes.USAGE_GAME).setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION).build()).build();
            int[] now = new int[COUNT];
            try {
                for (int i = 0; i < COUNT; i++) {
                    byte[] wav = Native.menuSound(i);
                    if (wav.length == 0) continue;
                    boost(wav, MenuRules.boostGain(db));
                    File f = new File(cache, "menu_sound_" + gen + "_" + i + ".wav");
                    Files.write(f.toPath(), wav);
                    now[i] = p.load(f.getAbsolutePath(), 1);
                }
            } catch (IOException e) {
                android.util.Log.w("superpaperflip", "menu sounds", e);
            }
            synchronized (MenuSounds.class) {
                if (gen != generation) {
                    p.release();
                    return;
                }
                System.arraycopy(now, 0, ids, 0, COUNT);
                pool = p;
            }
        }, "menu-sounds").start();
    }

    static synchronized void release() {
        if (pool != null) pool.release();
        pool = null;
        started = false;
        generation++;
    }

    private static void boost(byte[] wav, float gain) {
        ByteBuffer b = ByteBuffer.wrap(wav).order(ByteOrder.LITTLE_ENDIAN);
        for (int i = 44; gain > 1 && i + 1 < wav.length; i += 2) b.putShort(i, (short) Math.max(-32768, Math.min(32767, Math.round(b.getShort(i) * gain))));
    }

    static void play(MainActivity a, int sound) {
        float v = MainActivity.muted() ? 0 : MenuRules.volumeGain(a.prefs.getInt("volume", 100));
        PLAY.execute(() -> {
            synchronized (MenuSounds.class) {
                if (pool != null && ids[sound] != 0) pool.play(ids[sound], v, v, 1, 0, 1);
            }
        });
    }
}
