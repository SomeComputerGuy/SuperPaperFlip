package io.github.somecomputerguy.superpaperflip;

import android.media.AudioAttributes;
import android.media.AudioFormat;
import android.media.AudioTrack;
import android.media.VolumeShaper;
import android.os.Process;
import android.util.Log;

import java.util.function.IntUnaryOperator;

/** Plays songs of the player's disc without the game (runtime/src/setup_songs.cpp decodes them). */
final class MenuMusic {
    private MenuMusic() {}

    private static final int FADE_MS = 400, END_MS = 3000, FRAMES = 1024, AHEAD_MS = 1000;

    static final AudioAttributes SOUND = new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_GAME)
            .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build();

    static final float CEILING = 31000f, RELEASE = 2.1e-4f;  // as in runtime/src/audio_queue.cpp

    static volatile float gain = 1, volume = 1;  // what the player set (MenuRules.boostGain, volumeGain)

    private static final String KEY = "menu_music";

    private static Player player;  // the menu's, not that of the pages

    static boolean wanted(MainActivity a) { return a.prefs.getBoolean(KEY, true); }

    static void tap(MainActivity a) {
        a.prefs.edit().putBoolean(KEY, !wanted(a)).apply();
        play(a, true);
    }

    /** The game's title song while the menu is open, if the player wants it. */
    static synchronized void play(MainActivity a, boolean open) {
        if (!open || !wanted(a)) {
            if (player != null) player.halt();
            player = null;
            return;
        }
        int song = player == null ? Native.songAfter(-1) : -1;
        if (song < 0) return;
        player = new Player(song, 0, s -> s);
        player.start();
    }

    static synchronized void fadeOut(long ms) {
        if (player != null) player.fadeOut(ms);
    }

    static final class Level {
        float limit = 1, fade, fadeTo = 1, fadeStep;

        void fade(float to, long ms, int rate) {
            fadeTo = to;
            fadeStep = Math.abs(to - fade) / Math.max(1, ms * rate / 1000f);
        }

        void process(short[] pcm, int n, int channels) {
            for (int i = 0; i + channels <= n; i += channels) {
                fade = fade < fadeTo ? Math.min(fadeTo, fade + fadeStep) : Math.max(fadeTo, fade - fadeStep);
                float peak = 0;
                for (int c = 0; c < channels; c++) peak = Math.max(peak, Math.abs(pcm[i + c] * gain));
                limit = Math.min(peak > CEILING ? CEILING / peak : 1f, limit + (1f - limit) * RELEASE);
                float k = gain * limit * fade * (MainActivity.muted() ? 0 : volume);
                for (int c = 0; c < channels; c++) pcm[i + c] = (short) Math.max(-32768, Math.min(32767, Math.round(pcm[i + c] * k)));
            }
        }
    }

    static final class Player extends Thread {
        private final Object places = new Object();
        private int song, before = -1;     // `before`: the one until now, of which some can still wait to be heard
        private long at, beforeAt, written;  // in frames: in each of them, and handed to Android. This thread changes all of these, under `places`
        private final Level level = new Level();
        private final IntUnaryOperator next;
        private volatile boolean done;
        private volatile boolean leaving;
        private volatile AudioTrack track;

        /** `next`: the song after one, or -1 */
        Player(int song, long from, IntUnaryOperator next) {
            super("menu-music");
            this.song = song;
            this.next = next;
            at = from;
        }

        /** What waits to be played fades as well: the preparation leaves this thread little time, so that is a second. */
        void fadeOut(long ms) {
            leaving = true;
            AudioTrack t = track;
            if (t == null) return;
            try {
                t.createVolumeShaper(new VolumeShaper.Configuration.Builder().setDuration(ms).setCurve(new float[] {0, 1}, new float[] {1, 0})
                        .setInterpolatorType(VolumeShaper.Configuration.INTERPOLATOR_TYPE_LINEAR).build()).apply(VolumeShaper.Operation.PLAY);
            } catch (IllegalStateException ignored) {}
        }

        /** the song that is heard now, and its frame; this thread can be in the next song already */
        long[] heard() {
            AudioTrack t = track;
            synchronized (places) {
                long waits = 0;
                try {
                    if (t != null) waits = Math.max(0, written - (t.getPlaybackHeadPosition() & 0xFFFFFFFFL));
                } catch (IllegalStateException ignored) {}
                if (waits <= at || before < 0) return new long[] {song, Math.max(0, at - waits)};
                return new long[] {before, Math.max(0, beforeAt - (waits - at))};
            }
        }

        void halt() {
            done = true;
            AudioTrack t = track;
            if (t != null && t.getState() == AudioTrack.STATE_INITIALIZED) {
                try {
                    t.pause();
                    t.flush();
                } catch (IllegalStateException ignored) {}
            }
        }

        @Override
        public void run() {
            // the compiler keeps every processor busy meanwhile
            Process.setThreadPriority(Process.THREAD_PRIORITY_AUDIO);
            long stream = 0;
            AudioTrack out = null;
            try {
                long[] info = new long[2];  // frames a second, frames in all
                short[] pcm = new short[2 * FRAMES];
                boolean ending = false;
                int broken = -1;            // the first of the songs that could not be read, one after the other
                stream = Native.openSong(song, at, info);
                while (!done) {
                    int n = stream != 0 ? Native.readSong(stream, pcm) : 0;
                    if (n <= 0) {
                        if (stream == 0 || at == 0) {
                            if (broken == song) break;
                            if (broken < 0) broken = song;
                        }
                        Native.closeSong(stream);
                        stream = 0;
                        if (BuildConfig.DEBUG && out != null) Log.i("superpaperflip", "[music] song " + song + " ended, " + out.getUnderrunCount() + " gaps so far");
                        int following = next.applyAsInt(song);
                        synchronized (places) {
                            if (at > 0) {
                                before = song;
                                beforeAt = at;
                            }
                            song = following;
                            at = 0;
                        }
                        if (song < 0) break;
                        stream = Native.openSong(song, 0, info);
                        ending = false;
                        if (out != null) level.fade(1, FADE_MS, (int) info[0]);
                        continue;
                    }
                    broken = -1;
                    int rate = (int) info[0];
                    if (out == null) {
                        int mask = AudioFormat.CHANNEL_OUT_STEREO;
                        out = new AudioTrack.Builder()
                                .setAudioAttributes(SOUND)
                                .setAudioFormat(new AudioFormat.Builder().setEncoding(AudioFormat.ENCODING_PCM_16BIT).setSampleRate(rate).setChannelMask(mask).build())
                                .setBufferSizeInBytes(Math.max(AudioTrack.getMinBufferSize(rate, mask, AudioFormat.ENCODING_PCM_16BIT), rate * 4 * AHEAD_MS / 1000))
                                .setTransferMode(AudioTrack.MODE_STREAM).build();
                        track = out;
                        if (leaving) break;
                        level.fade(1, FADE_MS, rate);
                        if (!done) out.play();
                    }
                    long left = info[1] - at;
                    if (!ending && left <= (long) END_MS * rate / 1000) {  // the game's songs have no end of their own
                        ending = true;
                        level.fade(0, left * 1000 / rate, rate);
                    }
                    level.process(pcm, 2 * n, 2);
                    if (!done) out.write(pcm, 0, 2 * n);
                    synchronized (places) {
                        at += n;
                        written += n;
                    }
                }
            } catch (RuntimeException e) {
                Log.w("superpaperflip", "menu music stopped", e);
            } finally {
                track = null;
                if (out != null) {
                    if (BuildConfig.DEBUG) Log.i("superpaperflip", "[music] stopped in song " + song + " at " + at + ", " + out.getUnderrunCount() + " gaps");
                    try {
                        if (out.getState() == AudioTrack.STATE_INITIALIZED) {
                            out.pause();
                            out.flush();
                        }
                    } catch (IllegalStateException ignored) {}
                    try { out.release(); } catch (RuntimeException ignored) {}
                }
                Native.closeSong(stream);
            }
        }
    }
}
