package io.github.somecomputerguy.superpaperflip;

import android.media.AudioFocusRequest;
import android.media.AudioManager;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.view.KeyEvent;

/** The game's music while its code is prepared. */
final class SetupMusic {
    private SetupMusic() {}

    private static final String KEY = "setup_music";
    private static final int FADE_MS = 400, CUT_MS = 40, TAIL_MS = 300, ECHO_MS = 1000;

    private static volatile MenuMusic.Player player;
    private static AudioFocusRequest focus;
    private static long at, left = -ECHO_MS;  // left: when it was stopped last; Android calls it active for a moment after
    private static volatile int song = -1;  // the first one

    /** whether the opened disc has any */
    static boolean there() { return Native.songAfter(-1) >= 0; }

    static boolean playing() { return player != null && player.isAlive(); }

    static void play(MainActivity a, boolean asked) {
        AudioManager am = a.getSystemService(AudioManager.class);
        if (playing() || !a.prefs.getBoolean(KEY, true) || !there() || !asked && SystemClock.uptimeMillis() - left > ECHO_MS && am.isMusicActive()) return;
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
        final MenuMusic.Player[] p = new MenuMusic.Player[1];
        player = p[0] = new MenuMusic.Player(song, at, s -> {
            final int next = Native.songAfter(s);
            synchronized (SetupMusic.class) {
                if (player == p[0]) song = next;  // else the player has chosen another one meanwhile
            }
            return next;
        });
        player.start();
    }

    /** R or PageDown: the next song; L or PageUp: this one from its start, or the one before. true: it was one of them */
    static boolean key(KeyEvent e) {
        final boolean forward;
        switch (e.getKeyCode()) {
            case KeyEvent.KEYCODE_BUTTON_R1: case KeyEvent.KEYCODE_PAGE_DOWN: forward = true; break;
            case KeyEvent.KEYCODE_BUTTON_L1: case KeyEvent.KEYCODE_PAGE_UP: forward = false; break;
            default: return false;
        }
        if (!playing()) return false;
        if (e.getAction() == KeyEvent.ACTION_DOWN && e.getRepeatCount() == 0) step(forward);
        return true;
    }

    private static void step(boolean forward) {
        final MenuMusic.Player p = player;
        synchronized (SetupMusic.class) {
            song = Native.songStep(song, forward, p.heard());
            player = null;
        }
        at = 0;
        p.fadeOut(CUT_MS);
        new Handler(Looper.getMainLooper()).postDelayed(p::halt, 2 * CUT_MS);
        start();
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
        new Handler(Looper.getMainLooper()).postDelayed(p::halt, FADE_MS + TAIL_MS);
    }

    static void stop(MainActivity a, boolean fade) {
        if (playing()) left = SystemClock.uptimeMillis();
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
