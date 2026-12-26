package io.github.somecomputerguy.superpaperflip;

import android.media.AudioFocusRequest;
import android.media.AudioManager;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;

/** The game's music while its code is prepared. */
final class SetupMusic {
    private SetupMusic() {}

    private static final String KEY = "setup_music";
    private static final int FADE_MS = 400, TAIL_MS = 300;

    private static MenuMusic.Player player;
    private static AudioFocusRequest focus;
    private static long at, silentAt;
    private static volatile int song = -1;  // the first one

    /** whether the opened disc has any */
    static boolean there() { return Native.songAfter(-1) >= 0; }

    static boolean playing() { return player != null && player.isAlive(); }

    static void play(MainActivity a, boolean asked) {
        AudioManager am = a.getSystemService(AudioManager.class);
        if (playing() || !a.prefs.getBoolean(KEY, true) || !there() || !asked && am.isMusicActive()) return;
        stop(a, false);
        focus = new AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN).setAudioAttributes(MenuMusic.SOUND)
                .setOnAudioFocusChangeListener(SetupMusic::focusChanged).build();
        if (am.requestAudioFocus(focus) == AudioManager.AUDIOFOCUS_REQUEST_GRANTED) start();
    }

    private static void focusChanged(int change) {
        if (change == AudioManager.AUDIOFOCUS_LOSS || change == AudioManager.AUDIOFOCUS_LOSS_TRANSIENT) halt(false);
        else if (change == AudioManager.AUDIOFOCUS_GAIN && !playing()) start();
    }

    private static void start() {
        if (song < 0) song = Native.songAfter(-1);
        player = new MenuMusic.Player(song, at, s -> song = Native.songAfter(s));
        player.start();
    }

    private static void halt(boolean fade) {
        MenuMusic.Player p = player;
        player = null;
        if (p == null) return;
        at = p.heard();
        if (!fade || !p.isAlive()) {
            p.halt();
            return;
        }
        p.fadeOut(FADE_MS);
        silentAt = SystemClock.uptimeMillis() + FADE_MS + TAIL_MS;
        new Handler(Looper.getMainLooper()).postDelayed(p::halt, FADE_MS + TAIL_MS);
    }

    /** how long a song that fades out can still be heard */
    static long fading() { return Math.max(0, silentAt - SystemClock.uptimeMillis()); }

    static void stop(MainActivity a, boolean fade) {
        halt(fade);
        if (focus != null) a.getSystemService(AudioManager.class).abandonAudioFocusRequest(focus);
        focus = null;
    }

    static void tap(MainActivity a) {
        boolean on = !playing();
        a.prefs.edit().putBoolean(KEY, on).apply();
        if (on) play(a, true);
        else stop(a, false);
    }
}
